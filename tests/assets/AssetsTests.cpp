#include <cstdint>
#include <cstdlib>
#include <memory>
#include <string_view>
#include <type_traits>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>

#include "Assets.h"
#include <filesystem>
#include <fstream>
#include "archive/ArchiveHashes.h"
#include "archive/ArchiveReader.h"
#include "archive/ArchiveWriter.h"
#include "graphics/interface/WidgetAssembler.h"
#include "graphics/appearance/PlayerAppearanceBuilder.h"

namespace eld::asset {

struct AssetsTestAccess {
    static std::weak_ptr<const eld::archive::Archive> definitionSnapshot(const Assets& assets) {
        return assets.definitionSnapshot_;
    }
};

}

namespace {

static_assert(!std::is_copy_constructible_v<eld::asset::Assets>);
static_assert(!std::is_copy_assignable_v<eld::asset::Assets>);
static_assert(!std::is_move_constructible_v<eld::asset::Assets>);
static_assert(!std::is_move_assignable_v<eld::asset::Assets>);

struct DefinitionFixture {
    std::filesystem::path path;
    DefinitionFixture() {
        auto pattern = (std::filesystem::temp_directory_path() / "eldoria-definitions-XXXXXX").string();
        const auto* created = ::mkdtemp(pattern.data());
        REQUIRE(created);
        path = created;
        REQUIRE(std::ofstream(path / "main_file_cache.dat", std::ios::binary));
        for (int index = 0; index < 5; ++index) {
            REQUIRE(std::ofstream(path / ("main_file_cache.idx" + std::to_string(index)), std::ios::binary));
        }
    }
    ~DefinitionFixture() {
        std::error_code ignored;
        std::filesystem::remove_all(path, ignored);
    }
};

using Bytes = std::vector<std::uint8_t>;

void addDefinitionTable(eld::archive::ArchiveWriter& writer, std::string_view dataName,
                        std::string_view indexName, const Bytes& record) {
    Bytes data{0, 3, 0}; // Three records. The first has only a terminator.
    data.insert(data.end(), record.begin(), record.end());
    data.push_back(255); // The third record has an unknown opcode.
    writer.add({eld::archive::hashName(dataName), data});
    writer.add({eld::archive::hashName(indexName),
                {0, 3, 0, 1, 0, static_cast<std::uint8_t>(record.size()), 0, 1}});
}

template<class Store>
void checkDefinitionLookup(const Store& store, const char* decodeError) {
    CHECK(store.count() == 3);
    CHECK(store.listIds() == std::vector<std::uint16_t>{0, 1, 2});
    const auto empty = store.find(0);
    REQUIRE(empty);
    CHECK(empty->name == "null");
    const auto found = store.find(1);
    REQUIRE(found);
    CHECK_FALSE(store.find(3));
    CHECK_THROWS_WITH(store.read(3), "Definition ID 3 is outside the index");
    CHECK_THROWS_WITH(store.read(2), decodeError);
}

}

TEST_CASE("Definition Stores preserve native values, ID order and lookup errors", "[assets-composition][shared-definitions]") {
    eld::archive::ArchiveWriter writer;
    addDefinitionTable(writer, "loc.dat", "loc.idx", {
        1, 2, 0, 42, 10, 0, 7, 4, 2, 'G', 'a', 't', 'e', 10, 14, 3, 17, 0,
    });
    addDefinitionTable(writer, "obj.dat", "obj.idx", {
        1, 0, 7, 2, 'C', 'o', 'i', 'n', 10, 11, 12, 0, 0, 1, 44, 0,
    });
    addDefinitionTable(writer, "npc.dat", "npc.idx", {
        1, 2, 0, 42, 0, 7, 2, 'G', 'u', 'a', 'r', 'd', 10, 95, 0, 21, 107, 0,
    });

    const DefinitionFixture fixture;
    const eld::cache::Cache cache(fixture.path);
    auto config = cache.open(eld::cache::IndexId::Config);
    REQUIRE(config.create({{0}, eld::binary::CompressionType::None}) == 0);
    REQUIRE(config.create({{0}, eld::binary::CompressionType::None}) == 1);
    REQUIRE(config.create({writer.serialize(), eld::binary::CompressionType::None}) == 2);
    auto archive = std::make_shared<const eld::archive::Archive>(eld::archive::ArchiveReader{}.read(config, 2));
    const eld::location::LocationStore locations(cache, archive);
    const eld::item::ItemStore items(cache, archive);
    const eld::npc::NpcStore npcs(cache, archive);
    archive.reset();

    checkDefinitionLookup(locations, "Failed to decode location 2: Unknown location opcode 255");
    const auto locationDefinition = locations.read(1);
    static_assert(std::is_same_v<std::remove_cv_t<decltype(locationDefinition)>,
                                 std::shared_ptr<const eld::location::LocationDefinition>>);
    CHECK(locationDefinition == locations.read(1));
    CHECK(locationDefinition == locations.find(1));
    CHECK(locationDefinition != locations.read(0));
    const auto& location = *locationDefinition;
    CHECK(location.name == "Gate");
    CHECK(location.width == 3);
    CHECK_FALSE(location.solid);
    REQUIRE(location.models.size() == 2);
    CHECK(location.models[0].id == 42);
    CHECK(location.models[0].type == 10);
    CHECK(location.models[1].id == 7);
    CHECK(location.models[1].type == 4);

    checkDefinitionLookup(items, "Failed to decode item 2: Unknown item opcode 255");
    const auto& item = *items.read(1);
    CHECK(item.name == "Coin");
    CHECK(item.inventoryModelId == 7);
    CHECK(item.stackable);
    CHECK(item.value == 300);

    checkDefinitionLookup(npcs, "Failed to decode NPC 2: Unknown NPC opcode");
    const auto npcDefinition = npcs.read(1);
    static_assert(std::is_same_v<std::remove_cv_t<decltype(npcDefinition)>,
                                 std::shared_ptr<const eld::npc::NpcDefinition>>);
    CHECK(npcDefinition == npcs.read(1));
    CHECK(npcDefinition == npcs.find(1));
    CHECK(npcDefinition != npcs.read(0));
    const auto& npc = *npcDefinition;
    CHECK(npc.name == "Guard");
    CHECK(npc.modelIds == std::vector<std::uint16_t>{42, 7});
    CHECK(npc.combatLevel == 21);
    CHECK_FALSE(npc.clickable);
}

TEST_CASE("Assets wires native Stores and shares one immutable definition archive", "[assets-composition][cache-fixture]") {
    const auto* cachePath = std::getenv("ELDORIA_ASSET_TEST_CACHE");
    if (!cachePath || !*cachePath) {
        SKIP("Set ELDORIA_ASSET_TEST_CACHE to the native review cache");
    }

    std::weak_ptr<const eld::archive::Archive> archive;
    {
        const eld::asset::Assets assets(cachePath);
        archive = eld::asset::AssetsTestAccess::definitionSnapshot(assets);
        REQUIRE(archive.use_count() >= 13);

        CHECK(assets.frames.count() > 0);
        CHECK(assets.floors.count() > 0);
        CHECK(assets.fonts.count() > 0);
        CHECK(assets.identityKits.count() > 0);
        CHECK(assets.items.count() > 0);
        CHECK(assets.locations.count() > 0);
        CHECK(assets.messageAnimations.count() > 0);
        CHECK(assets.messages.count() > 0);
        CHECK(assets.midi.count() > 0);
        CHECK(assets.npcs.count() > 0);
        CHECK(assets.parameters.count() > 0);
        CHECK(assets.sprites.countFrames("mapscene.dat") > 0);
        CHECK(assets.textures.count() > 0);
        CHECK(assets.varbits.count() > 0);
        CHECK(assets.varps.count() > 0);
        REQUIRE(assets.widgets.count() > 0);
        const auto widgetId = assets.widgets.listIds().front();
        CHECK(eld::interface::WidgetAssembler(assets.widgets).assemble(widgetId).rootId == widgetId);

        const auto spot = assets.spotAnimations.read(0);
        REQUIRE(spot->modelId);
        REQUIRE(spot->sequenceId);
        CHECK(assets.models.contains(*spot->modelId));
        const auto sequence = assets.sequences.read(*spot->sequenceId);
        REQUIRE_FALSE(sequence->frames.empty());
        CHECK(assets.frames.findFrame(sequence->frames.front().primaryFrameId));
        CHECK(assets.regions.read(13108)->id == 13108);
    }
    CHECK(archive.expired());
}

TEST_CASE("Configuration edits retain unrelated members and immutable definitions",
          "[assets-composition][definition-publication]") {
    using namespace eld;
    const DefinitionFixture fixture;
    const cache::Cache cache(fixture.path);
    archive::ArchiveWriter writer;
    addDefinitionTable(writer, "flo.dat", "flo.idx", {6, 'a', 10, 0});
    addDefinitionTable(writer, "seq.dat", "seq.idx", {5, 2, 0});
    writer.add({archive::hashName("opaque"), Bytes(100, 12), true});
    auto config = cache.open(cache::IndexId::Config);
    REQUIRE(config.create({{0}, binary::CompressionType::None}) == 0);
    REQUIRE(config.create({{0}, binary::CompressionType::None}) == 1);
    REQUIRE(config.create({writer.serialize(archive::ArchiveCompression::MemberBzip2),
                           binary::CompressionType::Gzip}) == 2);
    const archive::ArchiveReader reader;
    const auto originalFile = config.get(2);
    const auto before = reader.read(originalFile);
    const auto shared = std::make_shared<const archive::Archive>(before);
    floor::FloorStore floors(cache, shared);
    sequence::SequenceStore sequences(cache, shared);
    sequence::SequenceStore detached(cache);
    const auto floorOwner = floors.read(1);
    const auto sequenceOwner = sequences.read(1);
    const auto stale = detached.read(1);
    auto edit = *sequenceOwner;
    edit.priority = 7;
    sequences.update(1, edit, sequenceOwner.get());
    CHECK(*sequences.read(1) == edit);
    CHECK(sequences.read(1) != sequenceOwner);
    const auto latestOwner = sequences.read(1);
    sequences.refresh(shared, originalFile.entry());
    CHECK(sequences.read(1) == latestOwner);
    CHECK(sequenceOwner->priority == 2);
    CHECK(floors.read(1) == floorOwner);
    CHECK(detached.read(1) == stale);
    detached.refresh();
    CHECK(*detached.read(1) == edit);
    const auto saved = config.get(2);
    edit.priority = 8;
    CHECK_THROWS_AS(detached.update(1, edit, stale.get()), cache::WriteConflict);
    CHECK(config.get(2).storedBytes() == saved.storedBytes());
    REQUIRE(sequences.create(edit) == 3);
    CHECK(*sequence::SequenceStore(cache).read(3) == edit);
    const auto after = reader.read(config.get(2));
    CHECK(reader.wrapperCompression(config.get(2)) == binary::CompressionType::Gzip);
    const auto memberBytes = [](const archive::Archive& source, std::string_view name) {
        const auto& member = source.get(name);
        return std::span(source.payload()).subspan(member.data.offset, member.data.size);
    };
    for (const auto name : {"flo.dat", "flo.idx", "opaque"}) {
        CHECK(std::ranges::equal(memberBytes(before, name), memberBytes(after, name)));
        CHECK(before.get(name).payload == after.get(name).payload);
    }
}

TEST_CASE("Widget publication preserves other widget bodies and archive members",
          "[assets-composition][definition-publication]") {
    using namespace eld;
    const DefinitionFixture fixture;
    const cache::Cache cache(fixture.path);
    auto config = cache.open(cache::IndexId::Config);
    for (int id = 0; id < 3; ++id) {
        REQUIRE(config.create({{0}, binary::CompressionType::None}) == id);
    }
    archive::ArchiveWriter source;
    source.add({archive::hashName("data"), {0, 0}});
    source.add({archive::hashName("unrelated"), Bytes(300, 80), true});
    REQUIRE(config.create({source.serialize(archive::ArchiveCompression::MemberBzip2),
                           binary::CompressionType::None}) == 3);

    interface::WidgetStore widgets(cache);
    const auto root = widgets.create({});
    const auto tooltip = widgets.create({.parentId = root, .type = 8, .text = "First"});
    const auto before = widgets.read(tooltip);
    auto edit = *before;
    edit.text = "Second";
    widgets.update(tooltip, edit, before.get());
    CHECK(widgets.read(tooltip)->text == "Second");
    CHECK(before->text == "First");
    const auto cold = interface::WidgetStore(cache).read(tooltip);
    CHECK(*cold == edit);
    const auto unparented = widgets.create({.type = 8, .text = "Free"});
    CHECK(widgets.listIds() == std::vector<std::uint16_t>{unparented, root, tooltip});
    CHECK_FALSE(widgets.read(unparented)->parentId);

    const auto saved = config.get(3);
    edit.parentId.reset();
    CHECK_THROWS_AS(widgets.update(tooltip, edit), std::invalid_argument);
    CHECK(config.get(3).storedBytes() == saved.storedBytes());
    CHECK(archive::ArchiveReader{}.read(saved).get("unrelated").payload == Bytes(300, 80));
}

TEST_CASE("Assets refreshes all indexed Stores from one native configuration snapshot",
          "[assets-composition][definition-publication][cache-fixture]") {
    const auto* source = std::getenv("ELDORIA_ASSET_TEST_CACHE");
    if (!source || !*source) SKIP("Set ELDORIA_ASSET_TEST_CACHE to the native review cache");

    const DefinitionFixture fixture;
    const auto overwrite = std::filesystem::copy_options::overwrite_existing;
    const auto copy = [&](const std::string& name) {
        const auto destination = fixture.path / name;
        std::filesystem::copy_file(std::filesystem::path(source) / name, destination, overwrite);
        std::filesystem::permissions(destination, std::filesystem::perms::owner_write,
                                     std::filesystem::perm_options::add);
    };
    copy("main_file_cache.dat");
    for (int index = 0; index < 5; ++index) {
        const auto name = "main_file_cache.idx" + std::to_string(index);
        copy(name);
    }

    eld::asset::Assets assets(fixture.path);
    const auto originalFloor = assets.floors.read(0);
    const auto originalNpc = assets.npcs.read(0);
    const auto item = assets.items.read(0);
    const auto oldArchive = eld::asset::AssetsTestAccess::definitionSnapshot(assets);

    const eld::cache::Cache cache(fixture.path);
    auto floor = *originalFloor;
    floor.name = "Definition refresh floor";
    eld::floor::FloorStore(cache).update(0, floor);
    auto npc = *originalNpc;
    npc.name = "Definition refresh NPC";
    eld::npc::NpcStore(cache).update(0, npc);

    CHECK(assets.floors.read(0) == originalFloor);
    CHECK(assets.npcs.read(0) == originalNpc);
    assets.refreshDefinitions();
    CHECK(*assets.floors.read(0) == floor);
    CHECK(*assets.npcs.read(0) == npc);
    CHECK(assets.items.read(0) == item);
    CHECK(assets.floors.read(0) != originalFloor);
    CHECK(assets.npcs.read(0) != originalNpc);
    CHECK(originalFloor->name != floor.name);
    CHECK(originalNpc->name != npc.name);
    CHECK(eld::asset::AssetsTestAccess::definitionSnapshot(assets).lock() != oldArchive.lock());
    const auto updatedFloor = assets.floors.read(0);
    assets.refreshDefinitions();
    CHECK(assets.floors.read(0) == updatedFloor);
}

TEST_CASE("Player appearance selection retains the original identity kit across refresh", "[appearance][ownership][integration]") {
    const DefinitionFixture fixture;
    const eld::cache::Cache cache(fixture.path);
    eld::archive::ArchiveWriter archive;
    using eld::archive::hashName;
    // Two eligible body-part-zero kits in native ID order.
    archive.add({hashName("idk.dat"), {0, 2, 1, 0, 2, 1, 0, 42, 0, 1, 0, 2, 1, 0, 7, 0}});
    archive.add({hashName("idk.idx"), {0, 2, 0, 7, 0, 7}});
    auto config = cache.open(eld::cache::IndexId::Config);
    REQUIRE(config.create({{0}, eld::binary::CompressionType::None}) == 0);
    REQUIRE(config.create({{0}, eld::binary::CompressionType::None}) == 1);
    REQUIRE(config.create({archive.serialize(), eld::binary::CompressionType::None}) == 2);

    const eld::identity_kit::IdentityKitStore reader(cache);
    const eld::graphics::PlayerAppearanceBuilder builder;
    auto selected = builder.defaultKit(0, reader);
    REQUIRE(selected);
    CHECK(selected == reader.read(0));
    auto replacement = *selected;
    replacement.selectable = false;
    eld::identity_kit::IdentityKitStore(cache).update(0, replacement);
    reader.refresh();

    CHECK_FALSE(reader.read(0)->selectable);
    CHECK(builder.defaultKit(0, reader) == reader.read(1));
    CHECK(selected->selectable);
    CHECK(selected->modelIds == std::vector<std::uint16_t>{42});
    const std::weak_ptr<const eld::identity_kit::IdentityKitDefinition> oldKit = selected;
    selected.reset();
    CHECK(oldKit.expired());
}
