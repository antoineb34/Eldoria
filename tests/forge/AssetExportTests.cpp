#include "image/ImageSession.h"
#include "graphics/image/PngWriter.h"
#include "model/ModelSession.h"
#include <filesystem>
#include <fstream>
#include <system_error>
#include <string>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include "../support/CacheFixture.h"
#include "animation/FrameDecoder.h"
#include "archive/ArchiveHashes.h"
#include "archive/ArchiveWriter.h"
#include "assets/model/ModelDecoder.h"
#include "assets/model/ModelStore.h"
#include "command/StagedInput.h"
#include "definition/npc/NpcDecoder.h"
#include "graphics/image/PngReader.h"
#include "graphics/model/format/ObjReader.h"
#include "inspection/WorldInspection.h"
#include "live/AssetActions.h"
#include "live/AssetExport.h"
#include "live/LiveWorkspace.h"
#include "region/RegionDecoder.h"

namespace {
using namespace eld;
using namespace eld::forge;
using Json = nlohmann::json;

struct ExportFixture {
    test::CacheFixture source;
    test::TemporaryDirectory state{"eldoria-export"};
    assets::model::Model triangle;

    ExportFixture() {
        REQUIRE(std::ofstream(source.root() / ".asset-pipeline-copy"));
        const auto cache = source.cache();
        auto config = cache.open(cache::IndexId::Config);
        using archive::hashName;
        constexpr auto raw = binary::CompressionType::None;
        const archive::ArchiveWriter definitions{{
            {hashName("npc.dat"),{0,1,1,1,0,0,0}}, {hashName("npc.idx"),{0,1,0,5}},
            {hashName("loc.dat"),{0,1,0}}, {hashName("loc.idx"),{0,1,0,1}},
            {hashName("flo.dat"),{0,1,1,0x86,0xa5,0x71,0}}, {hashName("flo.idx"),{0,1,0,5}}
        }};
        for (unsigned id = 0; id < 5; ++id) {
            const auto data = id == 2 ? definitions.serialize() : std::vector<std::uint8_t>{0};
            REQUIRE(config.create({data,raw}) == id);
        }
        const archive::ArchiveWriter metadata{{
            {hashName("model_version"),{}}, {hashName("model_crc"),{}}, {hashName("model_index"),{}},
            {hashName("map_index"),{}}, {hashName("map_version"),{}}, {hashName("map_crc"),{}}
        }};
        REQUIRE(config.create({metadata.serialize(),raw}) == 5);
        const archive::ArchiveWriter textures{{
            {hashName("index.dat"), {0,1,0,1,2,255,0,0,0,0,0,1,0,1,0}},
            {hashName("0.dat"),{0,0,1}}
        }};
        REQUIRE(config.create({textures.serialize(),raw}) == 6);
        triangle.vertices = {{-8,0,0},{8,0,0},{0,-8,0}};
        triangle.faces = {{.a=0,.b=1,.c=2,.color=5432}};
        REQUIRE(assets::model::ModelStore(cache).create(triangle) == 0);
    }

    LiveServiceOptions options() const {
        return {source.root(),state.path(),state.path() / "forge.sock","builder",{}};
    }
};

void edit(live::Workspace& workspace, const std::string& draft, const Json& target, const Json& commands) {
    const auto session = workspace.localEditorSession();
    const auto opened = workspace.run({{"op","open"},{"session",session},{"id","open-"+draft},
                                       {"draft",draft},{"target",target},{"shared",true}});
    INFO(opened.dump());
    REQUIRE(opened.at("ok") == true);
    const auto result = workspace.run({{"op","apply"},{"session",session},{"id","edit-"+draft},
                                       {"draft",draft},{"revision",0u},{"commands",commands}});
    INFO(result.dump());
    REQUIRE(result.at("ok") == true);
}

StagedInput exported(const live::Workspace& workspace, const Json& args) {
    const auto encoded = live::encodeAssetExport(workspace,args);
    auto input = StagedInput::read(encoded.at("output"));
    REQUIRE(encoded.at("format") == input.format);
    return input;
}

TEST_CASE("Working exports preserve model and NPC identity without allocating a draft", "[forge][asset-actions]") {
    const ExportFixture fixture;
    live::Workspace workspace(fixture.options());
    const Json model{{"family","model"},{"id",0u},{"format","native"}};
    const Json npc{{"family","npc"},{"id",0u}};
    const auto original = exported(workspace,model);
    CHECK(assets::model::ModelDecoder{}.decode(original.bytes) == fixture.triangle);
    CHECK(npc::NpcDecoder{}.decode(exported(workspace,npc).bytes).modelIds == std::vector<std::uint16_t>{0});
    Json obj{{"family","model"},{"id",0u},{"format","obj"}};
    CHECK_THROWS(exported(workspace,obj));
    obj["geometry_only"] = true;
    const auto geometry = graphics::ObjReader{}.read(exported(workspace,obj).bytes);
    REQUIRE(geometry.meshes.size() == 1);
    CHECK(geometry.meshes.front().faces.size() == 1);
    CHECK_THROWS_AS(exported(workspace,{{"family","model"},{"id",0u},{"file","unexpected.obj"}}),ForgeError);
    CHECK_THROWS_AS(exported(workspace,{{"family","model"},{"id",0u},{"frame",5u}}),ForgeError);
    CHECK(workspace.status().at("drafts").empty());

    edit(workspace,"shape",{{"type","model"},{"id",0u}},Json::array({
        {{"type","select_geometry"},{"save_as","all"},{"mesh","Cache mesh"},{"element","face"},{"query",{{"type","all"}}}},
        {{"type","recolor"},{"selection","all"},{"color",{1,1,1}}}
    }));
    edit(workspace,"actor",{{"type","definition"},{"family","npc"},{"id",0u}},Json::array({
        {{"type","definition.set"},{"fields",{{"name","Scout"}}}}
    }));
    const auto revision = workspace.projectRevision();
    const auto painted = exported(workspace,model);
    CHECK(painted == exported(workspace,{{"family","model"},{"source_draft","shape"},{"format","native"}}));
    CHECK(assets::model::ModelDecoder{}.decode(painted.bytes).faces.at(0).color == 127);
    const auto actor = npc::NpcDecoder{}.decode(exported(workspace,npc).bytes);
    CHECK(actor.name == "Scout");
    CHECK(actor.modelIds == std::vector<std::uint16_t>{0});
    CHECK_THROWS_AS(exported(workspace,{{"family","item"},{"source_draft","actor"}}),ForgeError);
    CHECK_THROWS_AS(exported(workspace,{{"family","npc"},{"source_draft","actor"},{"id",0u}}),ForgeError);
    CHECK(workspace.projectRevision() == revision);
    CHECK(*assets::model::ModelStore(workspace.projectCache()).read(0) == fixture.triangle);
}

TEST_CASE("PNG export uses working pixels even when native compilation cannot preserve alpha",
          "[forge][asset-actions]") {
    const ExportFixture fixture;
    live::Workspace workspace(fixture.options());
    const Json texture{{"family","texture"},{"id",0u}};
    const auto source = graphics::PngReader{}.read(exported(workspace,texture).bytes);
    REQUIRE(source.pixels.size() == 1);
    CHECK(source.pixels.front() == graphics::Rgba{255,0,0,255});
    edit(workspace,"ink",{{"type","texture"},{"id",0u}},Json::array({
        {{"type","fill"},{"selection","all"},{"colour",{1,2,3,73}}}
    }));
    REQUIRE_FALSE(workspace.projectView().diagnostics.empty());
    const auto png = exported(workspace,texture);
    CHECK(png == exported(workspace,{{"family","texture"},{"source_draft","ink"}}));
    const auto image = graphics::PngReader{}.read(png.bytes);
    CHECK(image.width == 1);
    CHECK(image.height == 1);
    CHECK(image.pixels.at(0) == graphics::Rgba{1,2,3,73});
    CHECK_THROWS_AS(exported(workspace,{{"family","sprite"},{"source_draft","ink"}}),ForgeError);
    CHECK_THROWS_AS(exported(workspace,{{"family","texture"},{"source_draft","ink"},{"format","obj"}}),ForgeError);
}

TEST_CASE("Frame sets and regions export native data from the named draft", "[forge][asset-actions]") {
    const ExportFixture fixture;
    live::Workspace workspace(fixture.options());
    edit(workspace,"motion",{{"type","frame_set"}},Json::array({
        {{"type","insert_slot"},{"slot",0},{"transform_type",1},{"groups",{0}}},
        {{"type","create_frame"},{"id",42},{"delay",3}},
        {{"type","set_transform"},{"id",42},{"slot",0},{"components",{1,2,3}}}
    }));
    const auto motion = exported(workspace,{{"family","frame_set"},{"source_draft","motion"}});
    const auto frames = assets::animation::FrameDecoder{}.decode(motion.bytes);
    REQUIRE(frames.frames.size() == 1);
    CHECK(frames.frames.at(0).id == 42);
    CHECK(frames.frames.at(0).transforms.at(0).y == 2);

    constexpr assets::region::RegionId id = 0x5050;
    edit(workspace,"zone",{{"type","world"},{"regions",{id}}},Json::array({
        {{"type","create_region"},{"id",id}}
    }));
    const auto pair = live::encodeAssetExport(workspace,{{"family","region"},{"id",id},{"source_draft","zone"}});
    CHECK(pair == live::encodeAssetExport(workspace,{{"family","region"},{"id",id}}));
    const auto terrain = StagedInput::read(pair.at("output"));
    const auto locations = StagedInput::read(pair.at("locations_output"));
    CHECK(terrain.format == "terrain");
    CHECK(locations.format == "locations");
    CHECK(assets::region::RegionDecoder{}.decode(id,terrain.bytes,locations.bytes) ==
          workspace.worldInspection("zone").session().sourceRegion(id));
    CHECK_THROWS_AS(live::encodeAssetExport(workspace,{{"family","region"},{"id",id+1},{"source_draft","zone"}}),ForgeError);
}

TEST_CASE("A region export installs both files or cleans up its newly created output",
          "[forge][asset-actions]") {
    test::TemporaryDirectory destination{"eldoria-export-pair"};
    const auto terrain = destination.path() / "terrain.bin";
    const auto locations = destination.path() / "locations.bin";
    const StagedInput first{"terrain",{1,2,3}};
    const StagedInput second{"locations",{4,5,6}};
    const Json pair{{"ok",true},{"output",first.describe()},{"locations_output",second.describe()}};

    CHECK_THROWS_AS(live::writeAssetExport(pair,terrain),ForgeError);
    CHECK(std::filesystem::is_empty(destination.path()));
    auto tampered = pair;
    tampered["locations_output"]["data"] = pair.at("output").at("data");
    CHECK_THROWS_AS(live::writeAssetExport(tampered,terrain,locations),ForgeError);
    CHECK(std::filesystem::is_empty(destination.path()));

    CHECK_THROWS_AS(live::writeAssetExport(pair,terrain,terrain),std::system_error);
    CHECK(std::filesystem::is_empty(destination.path()));
    REQUIRE(std::ofstream(locations) << "existing");
    CHECK_THROWS_AS(live::writeAssetExport(pair,terrain,locations),std::system_error);
    CHECK_FALSE(std::filesystem::exists(terrain));
    std::string original;
    REQUIRE(std::ifstream(locations) >> original);
    CHECK(original == "existing");

    REQUIRE(std::filesystem::remove(locations));
    live::writeAssetExport(pair,terrain,locations);
    CHECK(StagedInput::load(terrain,"terrain") == first);
    CHECK(StagedInput::load(locations,"locations") == second);
    CHECK_THROWS_AS(live::writeAssetExport(pair,terrain,locations),std::system_error);
    CHECK(StagedInput::load(terrain,"terrain") == first);
    CHECK(StagedInput::load(locations,"locations") == second);
}

TEST_CASE("A first stroke installs its native document only after durable acceptance", "[forge][pixel-tools]") {
    const ExportFixture fixture;
    {
        live::Workspace workspace(fixture.options());
        const auto session = workspace.localEditorSession();
        const auto journal = fixture.state.path() / "journal.jsonl";
        const auto size = std::filesystem::file_size(journal);
        const auto before = workspace.status();
        const Json commands = Json::array({{{"type","pencil"},{"points",Json::array({Json::array({0,0})})},
                                            {"colour",{2,4,8,255}}}});
        const Json request{{"op","open"},{"id","first"},{"session",session},{"draft","tile"},
            {"document",true},{"shared",true},{"project_revision",workspace.projectRevision()},
            {"target",{{"type","texture"},{"id",0}}},{"commands",commands}};
        std::filesystem::resize_file(journal,64u*1024*1024-32);
        CHECK_THROWS_AS(workspace.run(request),ForgeError);
        CHECK(workspace.status().at("drafts") == before.at("drafts"));
        CHECK(workspace.projectRevision() == before.at("project_revision"));
        std::filesystem::resize_file(journal,size);
        const auto result = workspace.run(request);
        REQUIRE(result.at("ok") == true);
        CHECK(result.at("history_cursor") == 1);
        CHECK(workspace.run(request) == result);
        CHECK(workspace.imageInspection("tile").draft().pixels.front() == graphics::Rgba{2,4,8,255});
    }
    live::Workspace recovered(fixture.options());
    CHECK(recovered.imageInspection("tile").draft().pixels.front() == graphics::Rgba{2,4,8,255});
    const auto undo = recovered.run({{"op","undo"},{"session",recovered.localEditorSession()},
                                      {"id","back"},{"draft","tile"},{"revision",1u}});
    REQUIRE(undo.at("ok") == true);
    CHECK(recovered.imageInspection("tile").draft().pixels.front() == graphics::Rgba{255,0,0,255});
}

TEST_CASE("A rejected asset never occupies a draft slot or consumes its request ID", "[forge][asset-actions]") {
    const ExportFixture fixture;
    const auto journal = fixture.state.path() / "journal.jsonl";
    {
        live::Workspace workspace(fixture.options());
        const auto session = workspace.localEditorSession();
        const auto size = std::filesystem::file_size(journal);
        const auto before = workspace.status();
        const auto file = fixture.state.path() / "square.png";
        const graphics::RgbaImage image{1,1,{{34,56,78,255}}};
        graphics::PngWriter{}.write(file,image);
        auto request = live::prepareAssetAction("import","square",{{"family","texture"},{"file",file.string()}});
        request.update({{"session",session},{"id","attempt"}});
        auto invalid = request;
        invalid["arguments"]["input"]["decoder_version"] = 999;
        CHECK_FALSE(workspace.run(invalid).at("ok").get<bool>());
        CHECK(std::filesystem::file_size(journal) == size);

        // A sparse file simulates an exhausted journal in this private fixture.
        std::filesystem::resize_file(journal,64u*1024*1024-32);
        CHECK_THROWS_AS(workspace.run(request),ForgeError);
        CHECK(workspace.status().at("drafts") == before.at("drafts"));
        CHECK(workspace.status().at("change") == before.at("change"));
        std::filesystem::resize_file(journal,size);
        const auto accepted = workspace.run(request);
        REQUIRE(accepted.at("ok") == true);
        CHECK(workspace.run(request) == accepted);
        CHECK(workspace.status().at("active_documents") == 1);
        REQUIRE(std::filesystem::remove(file));
    }
    live::Workspace recovered(fixture.options());
    CHECK(recovered.status().at("active_documents") == 1);
    CHECK(recovered.imageInspection("square").draft().pixels.front() == graphics::Rgba{34,56,78,255});
}

TEST_CASE("A model copy retains authoring commands, fractional geometry and a separate history",
          "[forge][asset-actions]") {
    const ExportFixture fixture;
    const auto path = fixture.state.path() / "fractional.obj";
    REQUIRE(std::ofstream(path) << "o marker\nv 0 0 0\nv 5.25 0 0\nv 0 4 0\nf 1 2 3\n");
    live::Workspace workspace(fixture.options());
    const auto session = workspace.localEditorSession();
    auto request = live::prepareAssetAction("import","original",{{"family","model"},{"file",path.string()}});
    request.update({{"id","initial"},{"session",session}});
    REQUIRE(workspace.run(request).at("ok") == true);
    REQUIRE(std::filesystem::remove(path));
    const Json commands = Json::array({{{"type","primitive"},{"kind","cube"},{"name","Block"},{"size",{4,6,8}}}});
    const auto edited = workspace.run({{"op","apply"},{"id","add-block"},{"session",session},
        {"draft","original"},{"revision",0u},{"commands",commands}});
    REQUIRE(edited.at("ok") == true);
    auto copy = live::prepareAssetAction("copy","twin",{{"family","model"},{"source_draft","original"},{"revision",1u}});
    copy.update({{"id","clone"},{"session",session}});
    const auto result = workspace.run(copy);
    INFO(result.dump());
    REQUIRE(result.at("ok") == true);
    CHECK(workspace.modelInspection("twin").draft().document.meshes.size() == 2);
    CHECK(workspace.modelInspection("twin").draft().document.meshes.front().vertices[1].position.x == 5.25f);
    REQUIRE(workspace.run({{"op","undo"},{"id","remove-block"},{"session",session},
        {"draft","original"},{"revision",1u}}).at("ok") == true);
    CHECK(workspace.modelInspection("original").draft().document.meshes.size() == 1);
    CHECK(workspace.modelInspection("twin").draft().document.meshes.size() == 2);
}

}
