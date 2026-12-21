#include <cstdlib>
#include <fstream>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>

#include "animation/FrameEncoder.h"
#include "archive/ArchiveHashes.h"
#include "archive/ArchiveWriter.h"
#include "command/CommandExecutor.h"
#include "command/CommandReader.h"
#include "command/CommandWriter.h"
#include "definition/DefinitionSession.h"
#include "definition/DefinitionFields.h"
#include "authoring/definition/DefinitionProperties.h"
#include "explorer/raw/NativePropertyLink.h"
#include <set>
#include "live/LiveWorkspace.h"
#include <nlohmann/json.hpp>
#include "definition/item/ItemStore.h"
#include "definition/npc/NpcStore.h"
#include "definition/npc/NpcDecoder.h"
#include "definition/floor/FloorStore.h"
#include "definition/spot_animation/SpotAnimationStore.h"
#include "definition/sequence/SequenceStore.h"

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

TEST_CASE("Sequence authoring validates new frame references and preserves inherited references",
          "[forge][definition-forge]") {
    const Fixture fixture;
    const auto cache = fixture.cache();
    assets::animation::FrameSet frames;
    frames.frames = {{9, 1, {}}};
    constexpr auto Raw = binary::CompressionType::None;
    REQUIRE(cache.open(cache::IndexId::Animations).create({assets::animation::FrameEncoder{}.encode(frames), Raw}) == 0);

    sequence::SequenceStore sequences(cache);
    const sequence::SequenceDefinition historical{.frames = {{10, 11, 0}}};
    REQUIRE(sequences.create(historical) == 1);
    DefinitionSession edit(cache, {DefinitionFamily::Sequence, 1});
    edit.execute(CommandReader{}.readDefinitionEdit(DefinitionFamily::Sequence, R"({"priority":6})"));
    REQUIRE(edit.validate().valid());
    REQUIRE(edit.commit().id == 1);
    sequences.refresh();
    CHECK(sequences.read(1)->frames == historical.frames);

    auto bad = historical;
    bad.frames = {{9, 12, 0}};
    edit.replace(bad);
    const auto before = fixture.nativeConfiguration();
    const auto preview = edit.preview();
    REQUIRE(preview.references.errors.size() == 1);
    CHECK(preview.references.errors[0].message == "frames[0].secondaryFrameId references missing frame ID 12");
    CHECK_THROWS_AS(edit.commit(), ForgeError);
    CHECK(fixture.nativeConfiguration() == before);

    bad.frames[0] = {12, 9, 0};
    edit.replace(bad);
    CHECK_FALSE(edit.validate().valid());
    bad.frames[0] = {9, 9, 0};
    edit.replace(bad);
    REQUIRE(edit.validate().valid());
    REQUIRE(edit.commit().id == 1);
    CHECK(sequence::SequenceStore(cache).read(1)->frames == bad.frames);
}

TEST_CASE("NPC override recipe reopens without changing immutable base", "[forge][definition-forge]") {
    const Fixture fixture;
    const auto before = fixture.nativeConfiguration();
    REQUIRE(std::ofstream(fixture.root / ".eldoria-immutable-base"));
    const auto cache = fixture.cache();
    const DefinitionTarget target{DefinitionFamily::Npc, 0};
    DefinitionSession draft(cache, target);
    const auto original = draft.draft();
    const auto initialBytes = draft.nativeEncoding();
    CHECK_FALSE(draft.modified());
    draft.execute(CommandReader{}.readDefinitionEdit(DefinitionFamily::Npc,
        R"({"name":"Custom goblin","scaleX":150,"scaleY":140})"));
    CHECK(draft.modified());
    const auto encoded = draft.nativeEncoding();
    CHECK(encoded != initialBytes);
    CHECK(eld::npc::NpcDecoder{}.decode(encoded) ==
        std::get<eld::npc::NpcDefinition>(draft.draft()));
    CHECK(draft.preview().nativeBytes == encoded.size());
    const auto path = fixture.root / "npc-override.json";
    CommandWriter{}.save(path, draft.recipe());
    DefinitionSession reopened(cache, target);
    reopened.execute(CommandReader{}.load(path));
    CHECK(reopened.draft() == draft.draft());
    CHECK(reopened.draft() != original);
    CHECK_THROWS_AS(reopened.commit(), ForgeError);
    reopened.execute(DefinitionCommand{original, std::nullopt});
    CHECK(reopened.draft() == original);
    REQUIRE(reopened.undo());
    CHECK(reopened.draft() == draft.draft());
    CHECK(fixture.nativeConfiguration() == before);
}

TEST_CASE("Human and agent definition edits share one recoverable revision history", "[forge][definition-forge][shared-authoring]") {
    using nlohmann::json;
    const Fixture fixture;
    const auto before = fixture.nativeConfiguration();
    const DefinitionTarget target{DefinitionFamily::Npc, std::uint16_t{0}, {}};
    const LiveServiceOptions options{
        fixture.root, fixture.root/"live-state", fixture.root/"forge.sock", "editor", {}};
    const auto encodedTarget = json::parse(CommandWriter{}.write(CommandSequence{target,{}})).at("target");
    const auto name = "shared-npc";
    std::uint64_t finalRevision = 0;
    {
        live::Workspace workspace(options);
        const auto editor = workspace.localEditorSession();
        const auto agent = workspace.run({{"op","join"},{"agent","agent"}}).at("session").get<std::string>();
        REQUIRE(workspace.run({{"op","open"},{"session",editor},{"id","open-npc"},{"draft",name},
            {"target",encodedTarget},{"shared",true}}).at("ok").get<bool>());
        const auto initial = workspace.definitionRevision(name);
        REQUIRE(initial);
        const auto revision = initial->revision;
        auto edited = workspace.definitionInspection(name).draft();
        std::get<npc::NpcDefinition>(edited).scaleX = 160;
        const auto native = workspace.applyDefinition(editor,name,revision,"human-scale",
            CommandSequence{target,{DefinitionCommand{edited,std::nullopt}}});
        REQUIRE(native.at("ok").get<bool>());
        const auto humanRevision = workspace.definitionRevision(name)->revision;

        auto agentEdit = json{{"op","apply"},{"session",agent},{"draft",name},
            {"revision",revision},{"id","agent-stale"},{"commands",json::array({
                {{"type","definition.set"},{"fields",{{"name","Agent guard"}}}}
            })}};
        const auto rejected = workspace.run(agentEdit);
        CHECK_FALSE(rejected.at("ok").get<bool>());
        CHECK(rejected.at("category") == "conflict");
        CHECK(workspace.definitionRevision(name)->revision == humanRevision);

        agentEdit["id"] = "agent-edit";
        agentEdit["revision"] = humanRevision;
        REQUIRE(workspace.run(agentEdit).at("ok").get<bool>());
        const auto current = workspace.definitionRevision(name)->revision;
        const auto& draft = std::get<npc::NpcDefinition>(workspace.definitionInspection(name).draft());
        CHECK(draft.scaleX == 160);
        CHECK(draft.name == "Agent guard");
        CHECK_FALSE(workspace.definitionRevision(name)->canUndo); // personal history, agent owns latest
        const auto inspection = workspace.run({{"op","inspect"},{"session",agent},{"draft",name},
            {"query","definition_native"}}).at("result");
        CHECK(inspection.at("revision") == current);
        CHECK(inspection.at("modified").get<bool>());
        const auto bytes = inspection.at("bytes").get<std::vector<std::uint8_t>>();
        CHECK(bytes == workspace.definitionInspection(name).nativeEncoding());
        CHECK(npc::NpcDecoder{}.decode(bytes) == draft);

        REQUIRE(workspace.run({{"op","undo"},{"session",agent},{"draft",name},
            {"revision",current},{"id","agent-undo"}}).at("ok").get<bool>());
        CHECK(std::get<npc::NpcDefinition>(workspace.definitionInspection(name).draft()).scaleX == 160);
        CHECK(workspace.definitionRevision(name)->canUndo); // human transaction is at the cursor
        REQUIRE(workspace.run({{"op","redo"},{"session",agent},{"draft",name},
            {"revision",workspace.definitionRevision(name)->revision},{"id","agent-redo"}}).at("ok").get<bool>());
        finalRevision = workspace.definitionRevision(name)->revision;
        CHECK(fixture.nativeConfiguration() == before);
    }
    {
        live::Workspace recovered(options);
        const auto revision = recovered.definitionRevision(name);
        REQUIRE(revision);
        CHECK(revision->revision == finalRevision);
        const auto& draft = std::get<npc::NpcDefinition>(recovered.definitionInspection(name).draft());
        CHECK(draft.name == "Agent guard");
        CHECK(draft.scaleX == 160);
        CHECK(recovered.definitionInspection(name).modified());
        CHECK(fixture.nativeConfiguration() == before);
    }
}

TEST_CASE("Explorer property metadata covers the shared Forge definition schema", "[forge][elforge][definition]") {
    using namespace eld::forge;
    using namespace eld::elforge;
    for (const auto family : {DefinitionFamily::Npc, DefinitionFamily::Location,
        DefinitionFamily::Item, DefinitionFamily::Floor, DefinitionFamily::IdentityKit,
        DefinitionFamily::Parameter, DefinitionFamily::Sequence, DefinitionFamily::SpotAnimation,
        DefinitionFamily::Varbit, DefinitionFamily::Varp}) {
        const auto fields = definitionFields(emptyDefinition(family));
        std::set<std::string> mapped;
        for (const auto& property : definitionProperties(family)) {
            const std::string field(property.field);
            INFO(field);
            CHECK(fields.contains(field));
            CHECK(mapped.insert(field).second);
            CHECK(property.opcodes.size() > 0);
            CHECK_FALSE(propertyLabel(field).empty());
        }
        CHECK(mapped.size() == fields.size());
    }
    CHECK(definitionProperties(DefinitionFamily::Message).empty());
    CHECK(definitionProperties(DefinitionFamily::MessageAnimation).empty());
}

TEST_CASE("Definition byte links select exact decoded fields and never invented defaults", "[forge][elforge][definition]") {
    using namespace eld::elforge;
    const std::vector<std::uint8_t> bytes{
        17,0,1,0,2,0,3,0,4,
        40,2,0,10,0,20,0,30,0,40,
        30,'A',10,32,'B',10,
        97,0,128,0
    };
    eld::binary::BinaryLayout layout;
    (void)eld::npc::NpcDecoder{}.decode(bytes,&layout);
    REQUIRE(layout.covers(bytes.size()));
    const auto walk=definitionFieldRanges(layout,"walkAnimationId",{14,17},bytes.size());
    REQUIRE(walk.size()==1);
    CHECK(walk[0].offset==1);
    CHECK(walk[0].size==2);
    const auto turn=definitionFieldRanges(layout,"turnRightAnimationId",{17},bytes.size());
    REQUIRE(turn.size()==1);
    CHECK(turn[0].offset==5);
    CHECK(turn[0].size==2);
    const auto recolor=definitionFieldRanges(layout,"recolors/1",{},bytes.size());
    REQUIRE(recolor.size()==1);
    CHECK(recolor[0].offset==15);
    CHECK(recolor[0].size==4);
    CHECK(definitionFieldRanges(layout,"recolors/2",{},bytes.size()).empty());
    const auto actions=definitionFieldRanges(layout,"actions",{30,31,32,33,34},bytes.size());
    REQUIRE(actions.size()==2);
    CHECK(actions[0].offset==20);
    CHECK(actions[1].offset==23);
    const auto scale=definitionFieldRanges(layout,"scaleX",{97},bytes.size());
    REQUIRE(scale.size()==1);
    CHECK(scale[0].offset==26);
    CHECK(scale[0].size==2);
    CHECK(definitionFieldRanges(layout,"scaleY",{98},bytes.size()).empty());
}

TEST_CASE("Typed model selection and recolor removal replay through the definition command schema", "[forge][definition-forge]") {
    using namespace eld::forge;
    using nlohmann::json;
    auto draft=emptyDefinition(DefinitionFamily::Npc);
    applyDefinitionCommand(draft,parseDefinitionFields(DefinitionFamily::Npc,json{
        {"modelIds",json::array({42,43})},
        {"recolors",json::array({json{{"source",5},{"destination",10}},json{{"source",6},{"destination",11}}})}
    }));
    CHECK(std::get<eld::npc::NpcDefinition>(draft).modelIds.size()==2);
    auto fields=definitionFields(draft);
    auto recolors=fields.at("recolors");
    recolors.erase(0);
    applyDefinitionCommand(draft,parseDefinitionFields(DefinitionFamily::Npc,json{{"recolors",recolors}}));
    REQUIRE(std::get<eld::npc::NpcDefinition>(draft).recolors.size()==1);
    CHECK(std::get<eld::npc::NpcDefinition>(draft).recolors.front().source==6);
    applyDefinitionCommand(draft,parseDefinitionFields(DefinitionFamily::Npc,json{{"recolors",json::array()}}));
    CHECK(std::get<eld::npc::NpcDefinition>(draft).recolors.empty());
    applyDefinitionCommand(draft,parseDefinitionFields(DefinitionFamily::Npc,json{{"modelIds",json::array({43})}}));
    REQUIRE(std::get<eld::npc::NpcDefinition>(draft).modelIds.size()==1);
    CHECK(std::get<eld::npc::NpcDefinition>(draft).modelIds.front()==43);
}

TEST_CASE("Model component links select individual IDs rather than the entire native list", "[forge][elforge][definition]") {
    using eld::elforge::definitionFieldRanges;
    const std::vector<std::uint8_t> bytes{1,2,0,5,0,6,60,1,0,9,91,0,7,0};
    eld::binary::BinaryLayout layout;
    (void)eld::npc::NpcDecoder{}.decode(bytes,&layout);
    REQUIRE(layout.covers(bytes.size()));
    const auto body=definitionFieldRanges(layout,"modelIds/1",{},bytes.size());
    REQUIRE(body.size()==1);
    CHECK(body[0].offset==4);
    CHECK(body[0].size==2);
    const auto extra=definitionFieldRanges(layout,"additionalModelIds/1",{},bytes.size());
    REQUIRE(extra.size()==1);
    CHECK(extra[0].offset==11);
    CHECK(extra[0].size==2);
    CHECK(definitionFieldRanges(layout,"additionalModelIds/0",{},bytes.size()).empty());
}

TEST_CASE("Document definition export includes only explicitly saved edits", "[forge][definition-forge][document-save]") {
    using nlohmann::json;
    const Fixture fixture;
    const auto before=fixture.nativeConfiguration();
    const LiveServiceOptions options{fixture.root,fixture.root/"document-state",fixture.root/"document.sock","editor",{}};
    const DefinitionTarget target{DefinitionFamily::Npc,std::uint16_t{0},{}};
    const auto encodedTarget=json::parse(CommandWriter{}.write(CommandSequence{target,{}})).at("target");
    {
        live::Workspace workspace(options);
        const auto editor=workspace.localEditorSession();
        const auto run=[&](json request) {
            const auto result=workspace.run(request);
            INFO(result.dump());
            REQUIRE(result.at("ok")==true);
            return result;
        };
        run({{"op","open"},{"session",editor},{"draft","npc-document"},{"id","open-npc-document"},
            {"document",true},{"shared",true},{"target",encodedTarget}});
        const auto change=[&](std::uint64_t revision,const char* id,unsigned scale) {
            run({{"op","apply"},{"session",editor},{"draft","npc-document"},{"id",id},{"revision",revision},
                {"commands",json::array({{{"type","definition.set"},{"fields",{{"scaleX",scale}}}}})}});
        };
        const auto exportSteps=[&] {
            return run({{"op","export-plan"},{"session",editor}}).at("plan").at("steps");
        };
        change(0,"unsaved",160);
        CHECK(exportSteps().empty());
        run({{"op","save_document"},{"session",editor},{"draft","npc-document"},{"id","save-npc"},{"revision",std::uint64_t{1}}});
        const auto saved=exportSteps();
        REQUIRE(saved.size()==1);
        change(2,"unsaved-again",180);
        CHECK(exportSteps()==saved);
        run({{"op","discard_document"},{"session",editor},{"draft","npc-document"},{"id","discard-npc"},{"revision",std::uint64_t{3}}});
        CHECK(std::get<npc::NpcDefinition>(workspace.definitionInspection("npc-document").draft()).scaleX==160);
    }
    {
        live::Workspace recovered(options);
        CHECK(std::get<npc::NpcDefinition>(recovered.definitionInspection("npc-document").draft()).scaleX==160);
        CHECK(recovered.status().at("drafts").at("npc-document").at("document_dirty")==false);
    }
    CHECK(fixture.nativeConfiguration()==before);
}
