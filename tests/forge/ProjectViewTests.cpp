#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "archive/ArchiveHashes.h"
#include "archive/ArchiveWriter.h"
#include "assets/model/ModelStore.h"
#include "definition/npc/NpcStore.h"
#include "graphics/appearance/NpcAppearanceBuilder.h"
#include "graphics/model/ModelBuilder.h"
#include "live/LiveWorkspace.h"
#include "live/ProjectInspection.h"
#include "session/Validation.h"
#include "publication/CacheFingerprint.h"

namespace {
using namespace eld;
using namespace eld::forge;
using Json = nlohmann::json;
using Bytes = std::vector<std::uint8_t>;
namespace fs = std::filesystem;

struct LinkedAssets {
    fs::path root;
    fs::path source;

    LinkedAssets() {
        auto pattern = (fs::temp_directory_path() / "eldoria-project-view-XXXXXX").string();
        REQUIRE(::mkdtemp(pattern.data()));
        root = pattern;
        source = root / "cache";
        fs::create_directory(source);
        REQUIRE(std::ofstream(source / ".asset-pipeline-copy"));
        REQUIRE(std::ofstream(source / "main_file_cache.dat", std::ios::binary));
        for (int id = 0; id < 5; ++id) {
            REQUIRE(std::ofstream(source / ("main_file_cache.idx" + std::to_string(id)), std::ios::binary));
        }

        using archive::ArchiveWriter;
        using archive::hashName;
        const cache::Cache cache(source);
        auto configs = cache.open(cache::IndexId::Config);
        constexpr auto raw = binary::CompressionType::None;
        REQUIRE(configs.create({{0}, raw}) == 0);
        REQUIRE(configs.create({{0}, raw}) == 1);

        // Each NPC has one body model (ID 0). Only NPC 0 will have a working scale.
        Bytes data{0, 200}, index{0, 200};
        for (int id = 0; id < 200; ++id) {
            data.insert(data.end(), {1, 1, 0, 0, 0});
            index.insert(index.end(), {0, 5});
        }
        const ArchiveWriter definitions{{{hashName("npc.dat"), data}, {hashName("npc.idx"), index}}};
        REQUIRE(configs.create({definitions.serialize(), raw}) == 2);
        REQUIRE(configs.create({{0}, raw}) == 3);
        REQUIRE(configs.create({{0}, raw}) == 4);
        const ArchiveWriter metadata{{{hashName("model_version"), {}}, {hashName("model_crc"), {}},
                                       {hashName("model_index"), {}}}};
        REQUIRE(configs.create({metadata.serialize(), raw}) == 5);
        const ArchiveWriter textures{{
            {hashName("index.dat"), {0, 1, 0, 1, 2, 255, 0, 0, 0, 0, 0, 1, 0, 1, 0}},
            {hashName("0.dat"), {0, 0, 1}}
        }};
        REQUIRE(configs.create({textures.serialize(), raw}) == 6);

        assets::model::Model triangle;
        triangle.vertices = {{-8, 0, 0}, {8, 0, 0}, {0, -8, 0}};
        triangle.faces = {{.a=0, .b=1, .c=2, .color=0, .textureId=0, .textureMappingIndex=0}};
        triangle.textureMappings = {{0, 1, 2}};
        REQUIRE(assets::model::ModelStore(cache).create(triangle) == 0);
    }

    ~LinkedAssets() {
        std::error_code ignored;
        fs::remove_all(root, ignored);
    }
};

const Bytes Red{255, 0, 0, 255};
const Bytes Green{0, 255, 0, 255};

void checkNpc(const cache::Cache& cache, float minimumX, const Bytes& rgba, std::uint16_t id = 0) {
    const auto definition = npc::NpcStore(cache).read(id);
    const auto body = graphics::NpcAppearanceBuilder{}.build(*definition, assets::model::ModelStore(cache));
    REQUIRE(body);
    const assets::image::TextureStore images(cache);
    graphics::TextureLibrary textures(images);
    const auto model = graphics::ModelBuilder(textures).build(*body);
    REQUIRE(model->bounds);
    CHECK(model->bounds->minimum.x == minimumX);
    REQUIRE(model->materials.size() == 1);
    REQUIRE(model->materials.front().texture);
    CHECK(model->materials.front().texture->rgba == rgba);
}

void checkCapture(live::Workspace& workspace, const Bytes& rgba) {
    const auto assembled = workspace.prepareCapture({{"draft","actor"},
        {"capture",{{"style","software_preview"}}}}).first;
    REQUIRE(assembled.scene.objects.size() == 1);
    const auto& npc = assembled.scene.objects.front().model;
    REQUIRE(npc);
    REQUIRE(npc->materials.size() == 1);
    REQUIRE(npc->materials.front().texture);
    CHECK(npc->materials.front().texture->rgba == rgba);

    for (const auto* mode : {"editable", "compiled"}) {
        CAPTURE(mode);
        const auto scene = workspace.prepareCapture({{"draft","body"},
            {"capture",{{"style","software_preview"},{"model_preview",mode}}}}).first;
        REQUIRE(scene.scene.objects.size() == 1);
        const auto& model = scene.scene.objects.front().model;
        REQUIRE(model);
        REQUIRE(model->meshes.size() == 1);
        REQUIRE(model->meshes.front().sections.size() == 1);
        const auto index = model->meshes.front().sections.front().materialIndex;
        const auto& material = model->materials.at(index);
        REQUIRE(material.texture);
        CHECK(material.texture->rgba == rgba);
    }
}

struct NativeRecords {
    Bytes npc, model, texture;
    explicit NativeRecords(const cache::Cache& cache)
        : npc(cache.open(cache::IndexId::Config).get(2).decodedBytes()),
          model(cache.open(cache::IndexId::Models).get(0).decodedBytes()),
          texture(cache.open(cache::IndexId::Config).get(6).decodedBytes()) {}
    bool operator==(const NativeRecords&) const = default;
};

struct Editor {
    live::Workspace& workspace;
    std::string session = workspace.localEditorSession();

    void open(const std::string& name, const Json& target) {
        const auto result = workspace.run({{"op","open"}, {"session",session}, {"id","open-" + name},
            {"draft",name}, {"target",target}, {"document",true}, {"shared",true}});
        INFO(result.dump());
        REQUIRE(result.at("ok") == true);
    }

    void edit(const std::string& name, const std::string& op, std::uint64_t revision,
              const Json& commands = Json::array()) {
        Json request{{"op",op}, {"session",session}, {"draft",name}, {"revision",revision},
                     {"id",name + "-" + op + "-" + std::to_string(revision)}};
        if (!commands.empty()) request["commands"] = commands;
        const auto result = workspace.run(request);
        INFO(result.dump());
        REQUIRE(result.at("ok") == true);
        CHECK(result.at("revision") == revision + 1);
    }
};

Json moveBody(int x) {
    return Json::array({
        {{"type","select_geometry"}, {"save_as","body"}, {"mesh","Cache mesh"},
         {"element","vertex"}, {"query",{{"type","all"}}}},
        {{"type","translate"}, {"selection","body"}, {"offset",{x,0,0}}}
    });
}

}

TEST_CASE("Browsing native NPCs leaves the project and draft budget untouched", "[forge][project-view]") {
    const LinkedAssets fixture;
    live::Workspace workspace({fixture.source, fixture.root / "state", fixture.root / "live.sock", "editor", {}});
    const auto first = workspace.projectView();
    for (std::uint16_t id = 0; id < 200; ++id) {
        const auto view = workspace.projectView();
        REQUIRE(view.revision == first.revision);
        REQUIRE(view.cache == first.cache);
        REQUIRE(npc::NpcStore(*view.cache).read(id)->modelIds == std::vector<std::uint16_t>{0});
    }
    CHECK(workspace.status().at("drafts").empty());
    CHECK(workspace.publishedAssets().empty());
}

TEST_CASE("Working NPC appearance resolves native model and texture history across restart",
          "[forge][project-view]") {
    const LinkedAssets fixture;
    const LiveServiceOptions options{fixture.source, fixture.root / "state", fixture.root / "live.sock", "editor", {}};
    const auto source = cacheFingerprint(fixture.source);
    const NativeRecords original{cache::Cache(fixture.source)};
    NativeRecords saved = original;
    {
        live::Workspace workspace(options);
        Editor editor{workspace};
        editor.open("actor", {{"type","definition"},{"family","npc"},{"id",0}});
        editor.open("body", {{"type","model"},{"id",0}});
        editor.open("paint", {{"type","texture"},{"id",0}});
        editor.edit("actor", "apply", 0, Json::array({
            {{"type","definition.set"}, {"fields",{{"scaleX",256}}}}
        }));
        const auto scaled = workspace.projectView();
        REQUIRE(scaled.diagnostics.empty());
        checkNpc(*scaled.cache, -16, Red);
        editor.edit("body", "apply", 0, moveBody(6));
        const auto translated = workspace.projectView();
        REQUIRE(translated.revision > scaled.revision);
        checkNpc(*translated.cache, -4, Red);
        checkCapture(workspace, Red);
        editor.edit("paint", "apply", 0, Json::array({
            {{"type","fill"}, {"selection","all"}, {"colour",Green}}
        }));
        const auto painted = workspace.projectView();
        REQUIRE(painted.revision > translated.revision);
        REQUIRE(painted.diagnostics.empty());
        checkNpc(*painted.cache, -4, Green);
        checkCapture(workspace, Green);
        checkNpc(*painted.cache, -2, Green, 1);
        checkNpc(*scaled.cache, -16, Red);
        checkNpc(*translated.cache, -4, Red);
        saved = NativeRecords(*painted.cache);
        CHECK(saved.npc != original.npc);
        CHECK(saved.model != original.model);
        CHECK(saved.texture != original.texture);

        editor.edit("body", "save_document", 1);
        editor.edit("paint", "save_document", 1);
        CHECK(NativeRecords(*workspace.projectView().cache) == saved);
        CHECK(NativeRecords(workspace.projectCache()) == original);
        CHECK(workspace.publishedAssets().empty());
        CHECK(cacheFingerprint(fixture.source) == source);
    }
    {
        live::Workspace workspace(options);
        Editor editor{workspace};
        const auto restored = workspace.projectView();
        CHECK(NativeRecords(*restored.cache) == saved);
        checkNpc(*restored.cache, -4, Green);
        checkCapture(workspace, Green);
        checkNpc(workspace.projectCache(), -8, Red);

        editor.edit("paint", "undo", 2);
        checkCapture(workspace, Red);
        checkNpc(*workspace.projectView().cache, -4, Red);
        editor.edit("body", "undo", 2);
        checkNpc(*workspace.projectView().cache, -16, Red);
        editor.edit("paint", "redo", 3);
        checkNpc(*workspace.projectView().cache, -16, Green);
        editor.edit("body", "redo", 3);
        CHECK(NativeRecords(*workspace.projectView().cache) == saved);

        editor.edit("body", "apply", 4, moveBody(3));
        checkNpc(*workspace.projectView().cache, 2, Green);
        editor.edit("body", "discard_document", 5);
        CHECK(NativeRecords(*workspace.projectView().cache) == saved);
        editor.edit("actor", "discard_document", 1);
        checkNpc(*workspace.projectView().cache, -2, Green);
        checkNpc(*restored.cache, -4, Green);

        // A delivered model becomes the new basis. Checkpointed paint is still independent.
        editor.edit("body", "deliver", 6);
        checkNpc(workspace.projectCache(), -2, Red);
        checkNpc(*workspace.projectView().cache, -2, Green);
        CHECK(NativeRecords(workspace.projectCache()).model == saved.model);
    }
    CHECK(cacheFingerprint(fixture.source) == source);
    CHECK(NativeRecords(cache::Cache(fixture.source)) == original);
}

TEST_CASE("Project inspection lists native records and reports bounded working references",
          "[forge][project-view]") {
    const LinkedAssets fixture;
    live::Workspace workspace({fixture.source, fixture.root / "state", fixture.root / "live.sock", "editor", {}});
    Editor editor{workspace};
    const auto project = [&](std::string_view query, Json arguments, std::string_view view = "working") {
        arguments["view"] = view;
        const auto reply = workspace.run({{"op","project"}, {"session",editor.session},
            {"query",query}, {"arguments",arguments}});
        INFO(reply.dump());
        REQUIRE(reply.at("ok") == true);
        CHECK(reply.at("view") == view);
        CHECK(reply.at("project_revision") == workspace.projectRevision());
        return reply.at("result");
    };
    const auto initial = project("list", {{"family","npc"}, {"first",198}, {"limit",1}});
    CHECK(initial.at("assets").at(0).at("id") == 198);
    CHECK(initial.at("next_first") == 199);
    const Json references{{"family","model"}, {"id",0}, {"search_family","npc"}, {"limit",1}};
    const auto first = project("uses", references);
    CHECK(first.at("coverage") == "partial");
    CHECK(first.at("scope").at("last") == 1023);
    CHECK(first.at("usages").at(0).at("source").at("id") == 0);
    CHECK(first.at("next_first") == 1);
    REQUIRE(workspace.status().at("drafts").empty());

    // Change one link. The named working NPC should leave the reverse lookup
    // immediately, even though neither source nor committed content changed.
    editor.open("actor", {{"type","definition"}, {"family","npc"}, {"id",0}});
    editor.edit("actor", "apply", 0, Json::array({
        {{"type","definition.set"}, {"fields",{{"name","Scout"}, {"modelIds",Json::array()}}}}
    }));
    const Json npc{{"family","npc"}, {"id",0}};
    const auto actor = project("asset", npc);
    CHECK(actor.at("fields").at("modelIds").empty());
    CHECK(actor.at("references").empty());
    const auto listed = project("list", {{"family","npc"}, {"name","scout"}});
    REQUIRE(listed.at("assets").size() == 1);
    CHECK(listed.at("assets").at(0).at("id") == 0);
    CHECK(project("uses", references).at("usages").at(0).at("source").at("id") == 1);
    for (const auto* view : {"source", "committed"}) {
        const auto baseline = project("asset", npc, view);
        CHECK(baseline.at("fields").at("modelIds") == Json::array({0}));
        CHECK(project("uses", references, view).at("usages").at(0).at("source").at("id") == 0);
    }
    editor.edit("actor", "undo", 1);
    CHECK(project("uses", references) == first);
}

TEST_CASE("Project inspection rejects invalid ranges before narrowing IDs", "[forge][project-view]") {
    const LinkedAssets fixture;
    const cache::Cache cache(fixture.source);
    const auto read = [&](std::string_view query, const Json& args) {
        return live::inspectProjectAssets(cache, {{"query",query}, {"arguments",args}});
    };
    for (const Json& id : {Json(-1), Json(65536), Json(2.5), Json("0")}) {
        CHECK_THROWS_AS(read("asset", {{"family","npc"}, {"id",id}}), ForgeError);
    }
    CHECK_THROWS_AS(read("list", {{"family","npc"}, {"limit",251}}), ForgeError);
    CHECK_THROWS_AS(read("list", {{"family","npc"}, {"first",8}, {"last",4}}), ForgeError);
    CHECK_THROWS_AS(read("list", {{"family","npc"}, {"unknown",true}}), ForgeError);
    CHECK_THROWS_AS(read("uses", {{"family","model"}, {"id",0}, {"search_family","npc"},
                                  {"first",0}, {"last",1024}}), ForgeError);
    const auto tail = read("uses", {{"family","model"}, {"id",0}, {"search_family","npc"}, {"first",65534}});
    CHECK(tail.at("scope").at("last") == 65535);
    CHECK(tail.at("usages").empty());
}

TEST_CASE("A failed native encoding preserves other working records and older pinned snapshots",
          "[forge][project-view]") {
    const LinkedAssets fixture;
    const LiveServiceOptions options{fixture.source, fixture.root / "state", fixture.root / "live.sock", "editor", {}};
    live::ProjectView retained;
    {
        live::Workspace workspace(options);
        Editor editor{workspace};
        editor.open("body", {{"type","model"},{"id",0}});
        editor.open("paint", {{"type","texture"},{"id",0}});
        editor.edit("body", "apply", 0, moveBody(6));
        retained = workspace.projectView();
        checkNpc(*retained.cache, -2, Red);

        // Partial alpha cannot be represented by the native indexed image.
        editor.edit("paint", "apply", 0, Json::array({
            {{"type","fill"}, {"selection","all"}, {"colour",{0,255,0,73}}}
        }));
        const auto failed = workspace.projectView();
        REQUIRE(failed.diagnostics.size() == 1);
        CHECK(failed.diagnostics.front().find("image/texture/0") != std::string::npos);
        checkNpc(*failed.cache, -2, Red);
        checkNpc(workspace.projectCache(), -8, Red);
        editor.edit("paint", "undo", 1);
        CHECK(workspace.projectView().diagnostics.empty());
        editor.edit("body", "undo", 1);
        checkNpc(*workspace.projectView().cache, -8, Red);
    }
    live::Workspace recovered(options);
    checkNpc(*recovered.projectView().cache, -8, Red);
    checkNpc(*retained.cache, -2, Red);
}
