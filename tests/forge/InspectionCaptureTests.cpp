#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>

#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <fstream>
#include <thread>

#include <nlohmann/json.hpp>
#include <unistd.h>

#include "capture/DraftCheckpoint.h"
#include "capture/ImageComparison.h"
#include "capture/WorldDiagnostics.h"
#include "command/CommandReader.h"
#include "inspection/AssetInspection.h"
#include "inspection/WorldInspection.h"
#include "observation/DraftObserver.h"
#include "render/scene/Pose.h"

using namespace eld;
using namespace eld::forge;
using nlohmann::json;

namespace {

class TemporaryDirectory {
public:
    TemporaryDirectory() {
        auto pattern = (std::filesystem::temp_directory_path()/"eldoria-draft-XXXXXX").string();
        if (!::mkdtemp(pattern.data())) throw std::runtime_error("Unable to allocate test directory");
        path = pattern;
    }
    ~TemporaryDirectory() {
        std::error_code ignored;
        std::filesystem::remove_all(path,ignored);
    }
    std::filesystem::path path;
};

const char* nativeCache() { return std::getenv("ELDORIA_ASSET_TEST_CACHE"); }

DraftCheckpoint checkpoint(unsigned generation) {
    return {"test",std::string(64,'a'),generation,12850,0,"Create a validated test view",
        CommandReader{}.read(R"({"format":"eldoria.forge","version":1,"target":{"type":"world","regions":[12850]},"commands":[]})"),
        CaptureView::Top};
}

template<class Test>
bool eventually(Test test) {
    using namespace std::chrono_literals;
    const auto end = std::chrono::steady_clock::now()+5s;
    do {
        if (test()) return true;
        std::this_thread::sleep_for(20ms);
    } while (std::chrono::steady_clock::now()<end);
    return false;
}

render::RenderObject triangle(render::AlphaMode mode = render::AlphaMode::Opaque,float alpha = 1) {
    render::RenderMaterial material{.alphaMode=mode,.doubleSided=true};
    render::RenderMesh mesh;
    mesh.vertices = {{{-1,-1,0},{0,0,1},{0,0},{1,0,0,alpha}},
                     {{1,-1,0},{0,0,1},{1,0},{1,0,0,alpha}},
                     {{0,1,0},{0,0,1},{.5,1},{1,0,0,alpha}}};
    mesh.indices = {0,1,2};
    mesh.sections = {{0,3,0}};
    return {.model=render::RenderModel::create({{mesh},{material}})};
}

}

TEST_CASE("Asset inspection pages native identities and resolves definition usages", "[integration][native-cache][inspection]") {
    if (!nativeCache()) SKIP("ELDORIA_ASSET_TEST_CACHE is required");
    const cache::Cache cache(nativeCache());
    const AssetInspection inspection(cache);
    const auto before = cacheFingerprint(nativeCache());
    const auto names = inspection.families();
    REQUIRE(std::ranges::is_sorted(names));
    REQUIRE(std::ranges::find(names,"sequence") != names.end());
    const auto page = inspection.list({"item",0,100,2,{}});
    REQUIRE(page.at("assets").size() == 2);
    REQUIRE(page.at("assets")[0].at("id") == 0);
    REQUIRE(page.at("next_first") == 2);
    REQUIRE(inspection.list({"item",0,100,2,{}}) == page);
    const auto item = inspection.inspect("item",0);
    const auto reference = item.at("references").front();
    REQUIRE(reference.at("family") == "model");
    REQUIRE(reference.at("present") == true);
    const auto usages = inspection.usages("model",reference.at("id").get<std::uint16_t>(),{"item",0,25,16,{}});
    REQUIRE(usages.at("usages").front().at("source").at("id") == 0);
    REQUIRE(usages.at("usages").front().at("fields").front() == "inventoryModelId");
    REQUIRE_THROWS(inspection.list({"item",0,100,0,{}}));
    REQUIRE(cacheFingerprint(nativeCache()) == before);
}

TEST_CASE("World inspection uses native tile samples and World pathfinding", "[integration][native-cache][inspection]") {
    if (!nativeCache()) SKIP("ELDORIA_ASSET_TEST_CACHE is required");
    const auto revision = cacheFingerprint(nativeCache());
    const cache::Cache cache(nativeCache());
    const WorldInspection inspection(cache,checkpoint(1).recipe);
    const auto tile = inspection.tile({3232,3232,0},{.5f,.5f});
    REQUIRE(tile.at("region")==12850);
    const auto& world = inspection.world();
    const auto* region = world.region(12850);
    REQUIRE(region);
    REQUIRE(tile.at("world_elevation").get<float>() == region->heightAt({3232,3232,0},{.5f,.5f}));
    REQUIRE(tile.at("blocked") == region->collision.blocked({3232,3232,tile.at("effective_plane").get<int>()}));
    REQUIRE(inspection.path({3232,3232,0},{3232,3232,0}).at("status") == "same_tile");
    REQUIRE(inspection.path({3232,3232,0},{3232,3232,1}).at("status") == "plane_mismatch");
    REQUIRE(inspection.placements({3200,3200,64,64,0},2,0).at("placements").size() == 2);
    const auto maps = worldDiagnostics(world,12850,0,0);
    REQUIRE(maps.collision.width==256);
    REQUIRE(maps.collision.pixels.size()==256*256);
    REQUIRE(maps.minElevation<=maps.maxElevation);
    REQUIRE(cacheFingerprint(nativeCache()) == revision);
}

TEST_CASE("Capture camera projection and metadata agree in software", "[unit][capture]") {
    auto scene = modelCaptureScene(triangle(),"test-revision");
    CaptureRequest request{.style=CaptureStyle::SoftwarePreview,.view=CaptureView::Explicit};
    request.camera = {.position={0,0,-5},.nearPlane=.5f,.farPlane=20,.viewportWidth=64,.viewportHeight=48};
    const auto projected = projectCapture(scene,request,{0,0,0});
    REQUIRE(projected);
    REQUIRE(projected->x==32);
    REQUIRE(projected->y==24);
    REQUIRE(projected->depth==5);
    auto result = capture(scene,request);
    const auto metadata = captureMetadata(scene,request,result);
    REQUIRE(metadata.at("dimensions")==json::array({64,48}));
    REQUIRE(metadata.at("revision")=="test-revision");
    REQUIRE(metadata.at("driver")=="CPU");
    REQUIRE(result.color.pixels.size()==64*48);
    request.camera.viewportWidth=0;
    REQUIRE_THROWS(resolveCamera(scene,request));
}

TEST_CASE("OpenGL capture identifies posed triangles and skips masked or transparent fragments", "[visual][opengl][capture]") {
    auto object = triangle();
    object.pose = render::Pose::create(object.model,{{math::Mat4::translation({.5f,0,0}),{}}});
    auto scene = modelCaptureScene(object,"pose-test",42);
    auto masked = triangle(render::AlphaMode::Masked,.1f);
    masked.transform.position = {0,0,1};
    scene.scene.objects.push_back(masked);
    scene.objects.emplace_back();
    auto transparent = triangle(render::AlphaMode::Blended,0);
    transparent.transform.position = {0,0,2};
    scene.scene.objects.push_back(transparent);
    scene.objects.emplace_back();

    CaptureRequest request{.style=CaptureStyle::LitWorld,.view=CaptureView::Explicit};
    request.camera={.position={0,0,6},.nearPlane=.5f,.farPlane=15,.viewportWidth=96,.viewportHeight=72};
    request.identification = request.depth = request.normals = request.wireframe = true;
    const auto result = capture(scene,request);
    REQUIRE(result.identifiers.size()==3);
    REQUIRE(result.identifiers[0].object==0);
    REQUIRE(result.identifiers[0].material==0);
    const auto point = projectCapture(scene,request,{.5f,0,0});
    REQUIRE(point);
    const auto pixel = std::size_t(point->y)*result.color.width+std::size_t(point->x);
    REQUIRE(result.identification.pixels[pixel] == graphics::Rgba{1,0,0,255});
    REQUIRE(result.normals.pixels[pixel].blue == 255);
    const auto posedOnly = projectCapture(scene,request,{1.2f,-.75f,0});
    REQUIRE(posedOnly);
    const auto shifted = std::size_t(posedOnly->y)*result.color.width+std::size_t(posedOnly->x);
    REQUIRE(result.identification.pixels[shifted] == graphics::Rgba{1,0,0,255});
    REQUIRE(result.linearDepth[pixel] == Catch::Approx(6).margin(.0001));
    REQUIRE(result.wireframe.pixels != result.color.pixels);
    REQUIRE(captureMetadata(scene,request,result).at("model")==42);
    REQUIRE(captureMetadata(scene,request,result).at("identification").at("ranges").size()==3);

    auto blended = triangle(render::AlphaMode::Blended,.25f);
    blended.transform.position={0,0,2};
    scene.scene.objects[2]=std::move(blended);
    const auto occluded = capture(scene,request);
    REQUIRE(occluded.identification.pixels[pixel] == graphics::Rgba{3,0,0,255});
    REQUIRE(occluded.linearDepth[pixel] == Catch::Approx(4).margin(.0001));
}

TEST_CASE("Aligned image comparison reports bounded channel errors and respects masks", "[unit][capture]") {
    const graphics::RgbaImage a{2,1,{{0,0,0,255},{0,0,0,255}}};
    const graphics::RgbaImage b{2,1,{{10,20,30,255},{1,2,3,255}}};
    const graphics::RgbaImage mask{2,1,{{0,0,0,255},{0,0,0,0}}};
    const auto result = compareImages(a,b,true,&mask);
    REQUIRE(result.compared==1);
    REQUIRE(result.changed==1);
    REQUIRE(result.maximumChannelError==30);
    REQUIRE(result.meanAbsoluteChannelError==15);
    REQUIRE(result.changedBounds==std::array<std::uint32_t,4>{0,0,1,1});
    REQUIRE(result.sideBySide.width==4);
    REQUIRE(compareImages(a,b,false).difference.pixels.empty());
    REQUIRE_FALSE(compatibleCaptures(json::object(),json::object()));
}

TEST_CASE("Draft checkpoints reject incomplete recipes and invalid integrity", "[unit][observation]") {
    const auto text = writeDraftCheckpoint(checkpoint(1));
    REQUIRE(readDraftCheckpoint(text).generation==1);
    REQUIRE_THROWS(readDraftCheckpoint(text.substr(0,text.size()/2)));
    auto tampered=json::parse(text);
    tampered["recipe_sha256"]=std::string(64,'0');
    REQUIRE_THROWS(readDraftCheckpoint(tampered.dump()));
    tampered=json::parse(text);
    tampered["generation"]=-1;
    REQUIRE_THROWS(readDraftCheckpoint(tampered.dump()));
    tampered=json::parse(text);
    tampered["validation"]="invalid";
    REQUIRE_THROWS(readDraftCheckpoint(tampered.dump()));
}

TEST_CASE("Draft observation keeps the last valid scene and discards a superseded generation", "[integration][observation]") {
    using namespace std::chrono_literals;
    const TemporaryDirectory temporary;
    const auto file = temporary.path/"draft.json";
    saveDraftCheckpoint(file,checkpoint(1));
    std::atomic<bool> slowStarted=false;
    std::atomic<bool> allowSlow=false;
    eld::elforge::DraftObserver observer(temporary.path,file,"test",
        [&](const auto&,const auto& incoming) {
            if (incoming.generation==3) {
                slowStarted=true;
                const auto end=std::chrono::steady_clock::now()+3s;
                while (!allowSlow && std::chrono::steady_clock::now()<end) std::this_thread::sleep_for(10ms);
            }
            if (incoming.generation==4) throw std::runtime_error("Invalid world draft");
            return CaptureScene{.revision=std::to_string(incoming.generation)};
        });
    REQUIRE(eventually([&] { return observer.latest().scene && observer.latest().scene->generation==1; }));
    std::ofstream(file) << "{";
    REQUIRE(eventually([&] { return !observer.latest().error.empty(); }));
    REQUIRE(observer.latest().scene->generation==1);
    saveDraftCheckpoint(file,checkpoint(3));
    REQUIRE(eventually([&] { return slowStarted.load(); }));
    saveDraftCheckpoint(file,checkpoint(4));
    allowSlow=true;
    REQUIRE(eventually([&] { return observer.latest().error=="Invalid world draft"; }));
    REQUIRE(observer.latest().scene->generation==1);
    saveDraftCheckpoint(file,checkpoint(5));
    REQUIRE(eventually([&] { return observer.latest().scene->generation==5; }));
    REQUIRE(observer.latest().error.empty());
}
