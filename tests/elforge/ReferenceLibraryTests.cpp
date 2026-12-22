#include <fstream>
#include <catch2/catch_test_macros.hpp>
#include "../support/TemporaryDirectory.h"
#include "inspection/ReferenceLibrary.h"
#include "inspection/CameraBookmarks.h"
#include "image/PngWriter.h"
#include "render/camera/CameraView.h"

namespace {
using namespace eld;
namespace fs = std::filesystem;
using Json = nlohmann::json;

void studio(const fs::path& root) {
    fs::create_directories(root/".studio");
    std::ofstream(root/".studio/install.json")<<"{}";
    fs::create_directories(root/"references/board");
    std::ofstream(root/"references/board/index.json")<<R"({"format":"eldoria.studio.references.v1","records":[]})";
}

TEST_CASE("Reference studies and feedback survive concurrent Studio edits", "[elforge][references]") {
    test::TemporaryDirectory temp;
    const auto root = temp.path();
    elforge::ReferenceLibrary board(root), other(root);
    REQUIRE_THROWS(board.refresh());
    studio(root);
    board.refresh();
    REQUIRE(board.records().empty());
    const graphics::RgbaImage image{2,1,{{25,61,95,255},{129,30,16,255}}};
    graphics::PngWriter{}.write(root/"study.png",image);
    std::ofstream(root/"river.json")<<"{}";
    auto first = board.add("study.png","River","original","west","deep bank","water, stones, WATER","",
                           "map-1","river.json");
    CHECK(board.find(first)->at("tags").size()==2);
    CHECK(board.find(first)->at("recipe")=="river.json");
    CHECK(board.find(first)->at("asset")=="map-1");
    CHECK_THROWS(board.add("study.png","River","original","west","bank","water","","","absent.json"));
    REQUIRE(first=="ref-0001");
    REQUIRE(board.image(first)==image);
    other.refresh();
    auto second = board.add("study.png","Bank","original","west","fitted shore","water, river",first);
    REQUIRE(board.find(second)->at("variant")==first);
    CHECK(board.search("rivER FITTED","study")==std::vector<std::string>{second});
    CHECK(board.search("river cloudy","").empty());
    other.review(first,"approved","Prefer the deep bank");
    CHECK_THROWS(board.review(first,"revision","Outdated feedback"));
    board.refresh();
    CHECK(board.search("","approved")==std::vector<std::string>{first});
    REQUIRE(board.records().size()==2);
    board.review(first,"revision","Check the bend");
    other.refresh();
    CHECK(other.find(first)->at("reviews").size()==2);
    CHECK_THROWS(board.review(second,"other","Unknown status"));
    CHECK_THROWS(board.add("study.png","test","original","west","bank","water","missing"));
    const auto file = root/"references/board/images"/board.find(first)->at("image").get<std::string>();
    std::ofstream(file,std::ios::trunc)<<"edited outside Studio";
    CHECK_THROWS(board.image(first));
    fs::remove(file);
    fs::create_symlink(root/"study.png",file);
    CHECK_THROWS(board.image(first));
}

TEST_CASE("Map bookmarks preserve the panned preview in the world renderer", "[elforge][camera]") {
    test::TemporaryDirectory temp;
    studio(temp.path());
    elforge::ReferenceLibrary board(temp.path());
    const math::Vec3 offset{9,-1.5f,21};
    const float height=4.75f, distance=18.25f, pitch=.56f;
    render::Camera preview;
    preview.nearPlane=.2f;
    preview.verticalFov=.76f;
    unsigned i=0;
    for (const auto yaw : {0.f, .68f, -2.2f, 7.01f}) {
        const auto name = "river-"+std::to_string(i++);
        auto spec = elforge::bookmarks::map(preview,3200,1800,20534,1,offset,height,yaw,pitch,distance);
        board.saveCamera(name,spec);
        CHECK_THROWS(board.saveCamera(name,spec));
        const auto saved = board.loadCamera(name);
        CHECK(saved.at("region")==20534);
        CHECK(saved.at("plane")==1);
        const auto request = forge::parseCaptureRequest(saved);
        const auto camera = forge::resolveCamera({},request);
        REQUIRE(camera.viewportWidth==2048);
        CHECK(camera.viewportHeight==1152);
        CHECK(camera.verticalFov==preview.verticalFov);
        CHECK(camera.nearPlane==preview.nearPlane);
        const auto restored = elforge::bookmarks::mapPose(request,camera,height);
        CHECK((restored.offset-offset).length()<.0001f);
        CHECK(std::abs(restored.pitch-pitch)<.0001f);
        CHECK(std::abs(std::sin(restored.yaw-yaw))<.0001f);
        // The same pose from a playtest capture camera has no explicit pivot.
        auto player = request;
        player.camera = camera;
        player.view = forge::CaptureView::Explicit;
        player.focus.reset();
        const auto same = elforge::bookmarks::mapPose(player,forge::resolveCamera({},player),height);
        CHECK((same.offset-offset).length()<.0001f);
        const float h = std::cos(pitch)*distance;
        preview.position = offset+math::Vec3{std::sin(yaw)*h,height+std::sin(pitch)*distance,std::cos(yaw)*h};
        preview.rotation = {pitch,yaw+std::numbers::pi_v<float>,0};
        const auto view = render::buildViewMatrix(preview);
        const auto basis = render::buildCameraView(camera);
        const math::Vec3 point{6,2,20};
        const auto projected = view.transformPoint(point);
        const auto delta = math::Vec3{point.x,point.y,-point.z}-camera.position;
        CHECK(std::abs(delta.dot(basis.right)-projected.x)<.0001f);
        CHECK(std::abs(delta.dot(basis.up)-projected.y)<.0001f);
        CHECK(std::abs(delta.dot(basis.forward)-projected.z)<.0001f);
    }
    CHECK_THROWS(board.cameraPath("../work"));
    CHECK_THROWS(board.cameraPath("a/b"));
    CHECK_THROWS(board.cameraPath(""));
}

TEST_CASE("Model bookmarks round trip through the Forge explicit camera parser", "[elforge][camera]") {
    render::Camera preview;
    preview.position={20,1,-170};
    preview.rotation={.1f,.4f,0};
    const auto spec=elforge::bookmarks::model(preview,720,480,143.f);
    const auto request = forge::parseCaptureRequest(spec);
    CHECK(request.style==forge::CaptureStyle::OpenGLPreview);
    CHECK(request.distance==143.f);
    const auto camera = forge::resolveCamera({},request);
    CHECK((camera.position-preview.position).length()==0.f);
    CHECK((camera.rotation-preview.rotation).length()==0.f);
}
}
