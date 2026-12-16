#include <cstdlib>
#include <fstream>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>

#include "archive/ArchiveHashes.h"
#include "archive/ArchiveWriter.h"
#include "command/CommandExecutor.h"
#include "command/CommandReader.h"
#include "command/CommandWriter.h"
#include "definition/DefinitionSession.h"
#include "definition/item/ItemStore.h"
#include "definition/npc/NpcStore.h"
#include "definition/floor/FloorStore.h"
#include "definition/spot_animation/SpotAnimationStore.h"

namespace {

using namespace eld;
using namespace eld::forge;

struct Fixture {
    std::filesystem::path root;

    Fixture() {
        auto pattern = (std::filesystem::temp_directory_path() / "eldoria-definition-forge-XXXXXX").string();
        const char* path = ::mkdtemp(pattern.data());
        REQUIRE(path);
        root = path;
        REQUIRE(std::ofstream(root / "main_file_cache.dat", std::ios::binary));
        for (int index = 0; index < 5; ++index) {
            REQUIRE(std::ofstream(root / ("main_file_cache.idx" + std::to_string(index)), std::ios::binary));
        }
        auto config = cache().open(cache::IndexId::Config);
        constexpr auto Raw = binary::CompressionType::None;
        REQUIRE(config.create({{0}, Raw}) == 0);
        REQUIRE(config.create({{0}, Raw}) == 1);
        archive::ArchiveWriter writer;
        for (const auto family : {"flo", "idk", "obj", "loc", "mes", "mesanim", "npc", "param",
                                  "seq", "spotanim", "varbit", "varp"}) {
            const bool item = std::string_view(family) == "obj";
            auto record = item ? std::vector<std::uint8_t>{0, 1, 1, 0, 42, 0} : std::vector<std::uint8_t>{0, 1, 0};
            writer.add({archive::hashName(std::string(family) + ".dat"), record});
            writer.add({archive::hashName(std::string(family) + ".idx"),
                        {0, 1, 0, static_cast<std::uint8_t>(record.size() - 2)}});
        }
        REQUIRE(config.create({writer.serialize(), Raw}) == 2);
        for (int id = 3; id < 6; ++id) REQUIRE(config.create({{0}, Raw}) == id);
        archive::ArchiveWriter textures;
        textures.add({archive::hashName("0.dat"), {0, 0}});
        REQUIRE(config.create({textures.serialize(), Raw}) == 6);
        // Contextual checks identify occupied cache entries independently of payload decoding.
        auto models = cache().open(cache::IndexId::Models);
        REQUIRE(models.create({{0}, Raw}) == 0);
        REQUIRE(models.create({{0}, Raw}) == 1);
    }

    ~Fixture() {
        std::error_code ignored;
        std::filesystem::remove_all(root, ignored);
    }

    eld::cache::Cache cache() const { return eld::cache::Cache(root); }

    auto nativeConfiguration() const { return cache().open(cache::IndexId::Config).get(2).storedBytes(); }
};

}

TEST_CASE("Forge replays definition fields without writing and commits explicitly", "[forge][definition-forge]") {
    const Fixture fixture;
    const auto cache = fixture.cache();
    const auto recipe = CommandReader{}.read(R"({
        "format":"eldoria.forge", "version":1,
        "target":{"type":"new_definition", "family":"item"},
        "commands":[{"type":"definition.set","fields":{"name":"Caf\u00e9"}},{
            "type":"definition.set","fields":{"inventoryModelId":1,"value":250,
                "recolors":[{"source":4,"destination":9}]}}]
    })");
    const auto serialized = CommandWriter{}.write(recipe);
    CHECK(CommandWriter{}.write(CommandReader{}.read(serialized)) == serialized);

    DefinitionSession first(cache, std::get<DefinitionTarget>(recipe.target));
    DefinitionSession replay(cache, first.target());
    CommandExecutor{}.execute(first, recipe);
    const auto recipePath = fixture.root / "item-recipe.json";
    CommandWriter{}.save(recipePath, recipe);
    CommandExecutor{}.execute(replay, CommandReader{}.load(recipePath));
    CHECK(first.draft() == replay.draft());
    DefinitionSession fromDraftRecipe(cache, first.target());
    fromDraftRecipe.execute(CommandReader{}.read(CommandWriter{}.write(first.recipe())));
    CHECK(first.draft() == fromDraftRecipe.draft());
    CHECK(first.compare() != "[]");
    CHECK(first.validate().valid());
    CHECK(item::ItemStore(cache).count() == 1);

    const auto original = first.draft();
    REQUIRE(first.undo());
    CHECK(std::get<item::ItemDefinition>(first.draft()) == item::ItemDefinition{});
    CHECK_FALSE(first.undo());
    REQUIRE(first.redo());
    CHECK(first.draft() == original);
    CHECK_THROWS_AS(CommandReader{}.readDefinitionEdit(DefinitionFamily::Item, R"({"value":10,"inventoryModelId":65536})"), ForgeError);
    CHECK(first.draft() == original);
    CHECK_THROWS_AS(CommandReader{}.readDefinitionEdit(DefinitionFamily::Item, R"({"id":10})"), ForgeError);

    const auto result = first.commit();
    CHECK(result.id == 1);
    CHECK(first.compare() == "[]");
    const auto saved = item::ItemStore(cache).read(*result.id);
    CHECK(saved->name == "Caf\xe9");
    CHECK(saved->inventoryModelId == 1);
    CHECK(saved->value == 250);
    CHECK(npc::NpcStore(cache).count() == 1);

    first.execute(CommandReader{}.readDefinitionEdit(DefinitionFamily::Item, R"({"value":120})"));
    CHECK(first.commit() == result);
    CHECK(item::ItemStore(cache).read(*result.id)->value == 120);
    CHECK(saved->value == 250);
}

TEST_CASE("Definition Forge rejects stale drafts and stops at failed recipe commands", "[forge][definition-forge]") {
    const Fixture fixture;
    const auto cache = fixture.cache();
    const DefinitionTarget target{DefinitionFamily::Npc, 0};
    const auto edit = [](std::string_view fields) {
        return CommandReader{}.readDefinitionEdit(DefinitionFamily::Npc, fields);
    };
    DefinitionSession first(cache, target);
    DefinitionSession stale(cache, target);
    first.execute(edit(R"({"name":"Redo checkpoint"})"));
    REQUIRE(first.undo());
    const auto original = first.draft();
    const CommandSequence badRecipe{target, {
        edit(R"({"name":"Shopkeeper"})"),
        DefinitionCommand{item::ItemDefinition{}, std::nullopt},
        edit(R"({"name":"Unused"})"),
    }};
    CHECK_THROWS_WITH(first.execute(badRecipe), "Command 2: Definition edit has the wrong family");
    CHECK(first.draft() == original);
    CHECK_FALSE(first.undo());
    REQUIRE(first.redo());
    CHECK(std::get<npc::NpcDefinition>(first.draft()).name == "Redo checkpoint");
    REQUIRE(first.undo());

    const CommandSequence goodRecipe{target, {
        edit(R"({"name":"Shopkeeper"})"),
        edit(R"({"walkAnimationId":0})"),
    }};
    first.execute(goodRecipe);
    REQUIRE(first.undo());
    CHECK(first.draft() == original);
    CHECK_FALSE(first.undo());
    REQUIRE(first.redo());
    CHECK(npc::NpcStore(cache).read(0)->name == "null");
    REQUIRE(first.commit().id == 0);
    stale.execute(edit(R"({"name":"Stale"})"));
    CHECK_THROWS_AS(stale.commit(), ForgeError);
    CHECK(npc::NpcStore(cache).read(0)->name == "Shopkeeper");
    stale.rollback();
    CHECK(std::get<npc::NpcDefinition>(stale.draft()).name == "null");
}

TEST_CASE("Definition reference checks distinguish retained legacy values from new references", "[forge][definition-forge]") {
    const Fixture fixture;
    const auto cache = fixture.cache();
    const auto before = fixture.nativeConfiguration();

    DefinitionSession item(cache, {DefinitionFamily::Item, 0});
    item.execute(CommandReader{}.readDefinitionEdit(DefinitionFamily::Item, R"({"name":"Legacy item"})"));
    CHECK(item.validate().valid()); // Existing unresolved inventory model ID 42 is retained.
    item.execute(CommandReader{}.readDefinitionEdit(DefinitionFamily::Item, R"({"inventoryModelId":43,"noteItemId":9})"));
    const auto replacement = item.preview();
    CHECK(replacement.native.valid());
    REQUIRE(replacement.references.errors.size() == 2);
    CHECK(replacement.references.errors[0].message == "inventoryModelId references missing model ID 43");
    CHECK(replacement.references.errors[1].message == "noteItemId references missing item ID 9");
    CHECK_THROWS_AS(item.commit(), ForgeError);

    DefinitionSession floor(cache, {DefinitionFamily::Floor, {}});
    floor.execute(CommandReader{}.readDefinitionEdit(DefinitionFamily::Floor, R"({"textureId":9})"));
    auto material = floor.preview();
    CHECK(material.native.valid());
    REQUIRE(material.references.errors.size() == 1);
    CHECK(material.references.errors[0].message == "textureId references missing texture ID 9");
    floor.execute(CommandReader{}.readDefinitionEdit(DefinitionFamily::Floor, R"({"textureId":0,"rgb":16777216})"));
    material = floor.preview();
    CHECK_FALSE(material.native.valid());
    CHECK(material.references.valid());

    DefinitionSession spot(cache, {DefinitionFamily::SpotAnimation, {}});
    spot.execute(CommandReader{}.readDefinitionEdit(DefinitionFamily::SpotAnimation, R"({"modelId":1,"sequenceId":9})"));
    const auto effect = spot.preview();
    CHECK(effect.native.valid());
    REQUIRE(effect.references.errors.size() == 1);
    CHECK(effect.references.errors[0].message == "sequenceId references missing sequence ID 9");

    DefinitionSession sequence(cache, {DefinitionFamily::Sequence, {}});
    sequence.execute(CommandReader{}.readDefinitionEdit(DefinitionFamily::Sequence, R"({"weaponItemId":512,"shieldItemId":0})"));
    CHECK(sequence.validate().valid());
    sequence.execute(CommandReader{}.readDefinitionEdit(DefinitionFamily::Sequence, R"({"weaponItemId":520})"));
    REQUIRE(sequence.preview().references.errors.size() == 1);
    CHECK(sequence.preview().references.errors[0].message == "weaponItemId references missing item ID 8");

    CHECK(fixture.nativeConfiguration() == before);
}

TEST_CASE("Definition drafts can be previewed and explicitly duplicated for every indexed family",
          "[forge][definition-forge]") {
    const Fixture fixture;
    const auto cache = fixture.cache();
    for (const auto family : {"floor", "identity_kit", "item", "location", "message", "message_animation",
                              "npc", "parameter", "sequence", "spot_animation", "varbit", "varp"}) {
        CAPTURE(family);
        const auto original = DefinitionSession(cache, {definitionFamily(family), 0}).draft();
        const auto before = fixture.nativeConfiguration();
        const auto recipe = CommandReader{}.read(std::string(R"({
            "format":"eldoria.forge","version":1,
            "target":{"type":"duplicate_definition","source_id":0,"family":")") + family + R"("},
            "commands":[]
        })");
        auto duplicate = DefinitionSession(cache, std::get<DefinitionTarget>(recipe.target));
        duplicate.execute(recipe);
        CHECK(duplicate.draft() == original);
        CHECK(duplicate.recipe().target == recipe.target);
        CHECK(duplicate.compare() == "[]");
        const auto preview = duplicate.preview();
        CHECK(preview.nativeBytes);
        CHECK(preview.native.valid());
        CHECK(preview.references.valid());
        CHECK(fixture.nativeConfiguration() == before);
        const auto published = duplicate.commit();
        REQUIRE(published.id == 1);
        CHECK_FALSE(published.copyFrom);
        CHECK(DefinitionSession(cache, {published.family, 0}).draft() == original);
        CHECK(DefinitionSession(cache, published).draft() == original);
    }
}

TEST_CASE("Widget tables remain outside indexed definition recipe dispatch", "[forge][definition-forge]") {
    CHECK_THROWS_WITH(CommandReader{}.read(R"({
        "format":"eldoria.forge","version":1,
        "target":{"type":"new_definition","family":"widget"},"commands":[]
    })"), "Unknown definition family widget");
}
