#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "render/scene/Raycast.h"

#include <cmath>
#include <numbers>
#include <utility>

TEST_CASE("Raycasts return the visible triangle and scene position without a window", "[render][raycast]")
{
    using namespace eld::render;
    eld::render::Scene scene;
    scene.camera.viewportWidth = scene.camera.viewportHeight = 200;
    scene.camera.verticalFov = std::numbers::pi_v<float> / 2;
    scene.camera.position = {10, 2, 6};

    eld::render::Model source;
    auto& mesh = source.meshes.emplace_back();
    mesh.vertices = {{{8, -1, 0}}, {{10, -1, 0}}, {{9, 1, 0}},
                     {{-1, -1, 0}}, {{1, -1, 0}}, {{0, 1, 0}}};
    mesh.indices = {0, 1, 2, 3, 4, 5};
    mesh.sections = {{0, 6, 0}};
    source.materials.emplace_back();
    const auto model = eld::render::Model::create(std::move(source));
    scene.objects.push_back({model, {{12, 4, -2}}});
    scene.objects.push_back({model, {{11, 3, 2}, {}, {2, 1, 1}}});

    CHECK_FALSE(raycast(scene, -1, 0));
    CHECK_FALSE(raycast(scene, 200, 100));
    const auto hit = raycast(scene, {125, 75});
    REQUIRE(hit);
    CHECK(hit->objectIndex == 1);
    CHECK(hit->meshIndex == 0);
    CHECK(hit->triangleIndex() == 1);
    CHECK(hit->position.x == Catch::Approx(11));
    CHECK(hit->position.y == Catch::Approx(3));
    CHECK(hit->position.z == Catch::Approx(2));
    CHECK(hit->depth == Catch::Approx(4));
    CHECK(hit->distance == Catch::Approx(std::sqrt(18.0f)));

    scene.objects.back().overlay = true;
    const auto throughOverlay = raycast(scene, 125, 75);
    REQUIRE(throughOverlay);
    CHECK(throughOverlay->objectIndex == 0);
    scene.objects.front().visible = false;
    CHECK_FALSE(raycast(scene, 125, 75));
}
