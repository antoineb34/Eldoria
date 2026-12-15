#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <string_view>
#include <type_traits>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>

#include "Assets.h"
#include "archive/ArchiveHashes.h"
#include "archive/ArchiveReader.h"
#include "archive/ArchiveWriter.h"

namespace eld::asset {

struct AssetsTestAccess {
    static std::weak_ptr<const eld::archive::Archive> definitionArchive(const Assets& assets) {
        return assets.definitionArchive_;
    }
};

}

namespace {

static_assert(!std::is_copy_constructible_v<eld::asset::Assets>);
static_assert(!std::is_copy_assignable_v<eld::asset::Assets>);
static_assert(!std::is_move_constructible_v<eld::asset::Assets>);
static_assert(!std::is_move_assignable_v<eld::asset::Assets>);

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
    CHECK(empty->id == 0);
    CHECK(empty->name == "null");
    const auto found = store.find(1);
    REQUIRE(found);
    CHECK(found->id == 1);
    CHECK_FALSE(store.find(3));
    CHECK_THROWS_WITH(store.data(3), "Definition ID 3 is outside the index");
    CHECK_THROWS_WITH(store.data(2), decodeError);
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

    auto archive = std::make_shared<const eld::archive::Archive>(
        eld::archive::ArchiveReader{}.parseOrThrow(writer.serialize()));
    const eld::location::LocationStore locations(archive);
    const eld::item::ItemStore items(archive);
    const eld::npc::NpcStore npcs(archive);
    archive.reset();

    checkDefinitionLookup(locations, "Failed to decode location 2: Unknown location opcode 255");
    const auto locationDefinition = locations.data(1);
    static_assert(std::is_same_v<std::remove_cv_t<decltype(locationDefinition)>,
                                 std::shared_ptr<const eld::location::LocationData>>);
    CHECK(locationDefinition == locations.data(1));
    CHECK(locationDefinition == locations.find(1));
    CHECK(locationDefinition != locations.data(0));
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
    const auto& item = items.data(1);
    CHECK(item.name == "Coin");
    CHECK(item.inventoryModelId == 7);
    CHECK(item.stackable);
    CHECK(item.value == 300);

    checkDefinitionLookup(npcs, "Failed to decode NPC 2: Unknown NPC opcode");
    const auto npcDefinition = npcs.data(1);
    static_assert(std::is_same_v<std::remove_cv_t<decltype(npcDefinition)>,
                                 std::shared_ptr<const eld::npc::NpcData>>);
    CHECK(npcDefinition == npcs.data(1));
    CHECK(npcDefinition == npcs.find(1));
    CHECK(npcDefinition != npcs.data(0));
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
    std::shared_ptr<const eld::animation::AnimationData> animation;
    {
        const eld::asset::Assets assets(cachePath);
        archive = eld::asset::AssetsTestAccess::definitionArchive(assets);
        REQUIRE(archive.use_count() == 4);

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
        CHECK(assets.widgets.resource(widgetId).rootId == widgetId);

        const auto& spot = assets.spotAnimations.resource(0);
        REQUIRE(spot.data.modelId);
        REQUIRE(spot.data.sequenceId);
        CHECK(spot.model == &assets.models.get(*spot.data.modelId));
        animation = assets.sequences.animation(*spot.data.sequenceId);
        REQUIRE(animation);
        CHECK(spot.sequence == animation);
        CHECK(assets.sequences.find(*spot.data.sequenceId) == animation);
        REQUIRE_FALSE(animation->frames.empty());
        const auto frameId = animation->data.frames.front().primaryFrameId;
        const auto frame = assets.frames.findFrame(frameId);
        REQUIRE(frame);
        CHECK(animation->frames.front().primary.frame == frame->frame);
        CHECK(animation->frames.front().primary.skeleton.data() == frame->skeleton.data());
        for (std::size_t index = 0; index < animation->frames.size(); ++index) {
            const auto& native = animation->data.frames[index];
            const auto& resolved = animation->frames[index];
            const auto cycles = native.duration ? native.duration : resolved.primary.frame->delay;
            CHECK(resolved.endMilliseconds - animation->frameStart(index) ==
                  std::max<std::uint16_t>(cycles, 1) * eld::animation::ClientCycleMilliseconds);
        }
        CHECK(assets.regions.read(13108).id == 13108);
    }
    CHECK(archive.expired());
    REQUIRE(animation->frames.front().primary.frame);
    CHECK(animation->frames.front().primary.frame->id == animation->data.frames.front().primaryFrameId);
}
