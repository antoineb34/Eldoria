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
#include "definition/widget/WidgetStore.h"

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
        for (const auto family : {"obj", "npc", "seq"}) {
            writer.add({archive::hashName(std::string(family) + ".dat"), {0, 1, 0}});
            writer.add({archive::hashName(std::string(family) + ".idx"), {0, 1, 0, 1}});
        }
        REQUIRE(config.create({writer.serialize(), Raw}) == 2);
        archive::ArchiveWriter widgets;
        widgets.add({archive::hashName("data"), {0, 0}});
        REQUIRE(config.create({widgets.serialize(), Raw}) == 3);
    }

    ~Fixture() {
        std::error_code ignored;
        std::filesystem::remove_all(root, ignored);
    }

    eld::cache::Cache cache() const { return eld::cache::Cache(root); }
};

}

TEST_CASE("Forge replays definition fields without writing and commits explicitly", "[forge][definition-forge]") {
    const Fixture fixture;
    const auto cache = fixture.cache();
    const auto recipe = CommandReader{}.read(R"({
        "format":"eldoria.forge", "version":1,
        "target":{"type":"new_definition", "family":"item"},
        "commands":[{"type":"definition.set","fields":{"name":"Caf\u00e9"}},{
            "type":"definition.set","fields":{"inventoryModelId":42,"value":250,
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
    CHECK_FALSE(std::get<item::ItemDefinition>(first.draft()).inventoryModelId);
    REQUIRE(first.redo());
    CHECK(first.draft() == original);
    CHECK_THROWS_AS(first.execute(DefinitionCommand{R"({"value":10,"inventoryModelId":65536})"}), ForgeError);
    CHECK(first.draft() == original);
    CHECK_THROWS_AS(first.execute(DefinitionCommand{R"({"id":10})"}), ForgeError);

    const auto result = first.commit();
    CHECK(result.id == 1);
    CHECK(first.compare() == "[]");
    const auto saved = item::ItemStore(cache).read(*result.id);
    CHECK(saved->name == "Caf\xe9");
    CHECK(saved->inventoryModelId == 42);
    CHECK(saved->value == 250);
    CHECK(npc::NpcStore(cache).count() == 1);

    first.execute(DefinitionCommand{R"({"value":120})"});
    CHECK(first.commit() == result);
    CHECK(item::ItemStore(cache).read(*result.id)->value == 120);
    CHECK(saved->value == 250);
}

TEST_CASE("Definition Forge rejects stale drafts and stops at failed recipe commands", "[forge][definition-forge]") {
    const Fixture fixture;
    const auto cache = fixture.cache();
    const DefinitionTarget target{DefinitionFamily::Npc, 0};
    DefinitionSession first(cache, target);
    DefinitionSession stale(cache, target);
    const CommandSequence recipe{target, {
        DefinitionCommand{R"({"name":"Shopkeeper"})"},
        DefinitionCommand{R"({"modelIds":[65536]})"},
        DefinitionCommand{R"({"name":"Unused"})"},
    }};
    CHECK_THROWS_WITH(first.execute(recipe), "Command 2: modelIds: Integer outside native range");
    CHECK(std::get<npc::NpcDefinition>(first.draft()).name == "Shopkeeper");
    CHECK(npc::NpcStore(cache).read(0)->name == "null");
    REQUIRE(first.commit().id == 0);
    stale.execute(DefinitionCommand{R"({"name":"Stale"})"});
    CHECK_THROWS_AS(stale.commit(), ForgeError);
    CHECK(npc::NpcStore(cache).read(0)->name == "Shopkeeper");
    stale.rollback();
    CHECK(std::get<npc::NpcDefinition>(stale.draft()).name == "null");
}

TEST_CASE("Forge edits widgets through the separately stored native table", "[forge][definition-forge]") {
    const Fixture fixture;
    const auto cache = fixture.cache();
    const auto recipe = CommandReader{}.read(R"({
        "format":"eldoria.forge", "version":1,
        "target":{"type":"new_definition", "family":"widget"},
        "commands":[{"type":"definition.set","fields":{"type":8,"text":"Example"}}]
    })");
    DefinitionSession session(cache, std::get<DefinitionTarget>(recipe.target));
    session.execute(recipe);
    CHECK(session.validate().valid());
    REQUIRE(session.commit().id == 0);
    const auto widget = interface::WidgetStore(cache).read(0);
    CHECK(widget->text == "Example");
    CHECK(item::ItemStore(cache).count() == 1);
    session.execute(DefinitionCommand{R"({"text":"Edited"})"});
    REQUIRE(session.commit().id == 0);
    CHECK(interface::WidgetStore(cache).read(0)->text == "Edited");
}
