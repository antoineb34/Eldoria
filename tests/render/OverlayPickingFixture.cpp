#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "map/ScenePicker.h"
#include "render/camera/LitWorldCamera.h"
#include "render/model/Model.h"

namespace {
using namespace eld::graphics;
using namespace eld::render;
using eld::math::Vec3;

Camera camera() {
    Camera view;
    view.viewportWidth = 600;
    view.viewportHeight = 400;
    view.nearPlane = 1.0f;
    view.farPlane = 100.0f;
    return view;
}

Model panel(AlphaMode alpha = AlphaMode::Opaque) {
    Model model;
    auto& mesh = model.meshes.emplace_back();
    mesh.vertices = {{{-0.5f, 0, 0}, {}, {0, 0}},
                     {{ 0.5f, 0, 0}, {}, {1, 0}},
                     {{ 0.5f, 4, 0}, {}, {1, 1}},
                     {{-0.5f, 4, 0}, {}, {0, 1}}};
    mesh.indices = {0,1,2, 0,2,3};
    mesh.sections = {{0,6,0}};
    model.materials.emplace_back().alphaMode = alpha;
    return model;
}

eld::math::Vec2 project(const Camera& cam, Vec3 point) {
    const auto view = opengl::buildLitWorldCamera(cam);
    const auto fromCamera = point - cam.position;
    const float depth = view.forward.dot(fromCamera);
    return {
        (1.0f + view.horizontalProjectionScale * view.right.dot(fromCamera) / depth) *
            cam.viewportWidth * 0.5f,
        (1.0f - view.verticalProjectionScale * view.up.dot(fromCamera) / depth) *
            cam.viewportHeight * 0.5f,
    };
}

}

TEST_CASE("Scene picking ignores an opaque overlay") {
    TextureManager textures;
    const ScenePicker picker;
    const auto opaque = Model::create(panel());

    RenderScene scene{camera(), {{opaque, {{0, -2, -8}}}}};
    const auto pixel = project(scene.camera, {0.2f, 0, -8});
    const auto baseline = picker.pick(scene, textures, pixel.x, pixel.y);
    REQUIRE(baseline);
    CHECK(baseline->objectIndex == 0);
    CHECK(baseline->depth == Catch::Approx(8.0f));

    scene.objects.push_back({opaque, {{0, -2, -2}}});
    const auto nearer = picker.pick(scene, textures, pixel.x, pixel.y);
    REQUIRE(nearer);
    CHECK(nearer->objectIndex == 1);
    CHECK(nearer->depth == Catch::Approx(2.0f));

    scene.objects.back().overlay = true;
    const auto underOverlay = picker.pick(scene, textures, pixel.x, pixel.y);
    REQUIRE(underOverlay);
    CHECK(underOverlay->objectIndex == baseline->objectIndex);
    CHECK(underOverlay->depth == Catch::Approx(baseline->depth));

    const RenderScene overlayOnly{scene.camera, {scene.objects.back()}};
    CHECK_FALSE(picker.pick(overlayOnly, textures, pixel.x, pixel.y));
}
