#include <catch2/catch_test_macros.hpp>

#include "render/backend/Backend.h"
#include "render/backend/software/SoftwareRenderer.h"

#include <cmath>
#include <utility>

TEST_CASE("A software backend draws the world without a graphics context", "[render]")
{
    using namespace eld::render;

    SoftwareRenderer software;
    Backend& backend = software;

    eld::render::Scene scene;
    scene.camera.viewportWidth = 32;
    scene.camera.viewportHeight = 32;
    scene.clearColor = {0.0f, 0.5f, 1.0f, 1.0f};

    eld::render::Model model;
    auto& mesh = model.meshes.emplace_back();
    mesh.vertices = {{{-1, -1, -3}}, {{1, -1, -3}}, {{0, 1, -3}}};
    mesh.indices = {0, 1, 2};
    mesh.sections = {{0, 3, 0}};
    model.materials.emplace_back();
    scene.objects.push_back({eld::render::Model::create(std::move(model))});

    backend.draw(scene);
    const auto& frame = software.framebuffer();
    REQUIRE(frame.color().width() == 32);
    REQUIRE(frame.color().height() == 32);
    CHECK(std::isfinite(frame.depth().at(16, 16)));

    scene.objects.clear();
    scene.camera.viewportWidth = 24;
    backend.draw(scene);
    REQUIRE(frame.color().width() == 24);
    CHECK(std::isinf(frame.depth().at(16, 16)));
    const auto pixel = frame.color().at(16, 16);
    CHECK(pixel.red == 0);
    CHECK(pixel.green == 128);
    CHECK(pixel.blue == 255);
    CHECK(pixel.alpha == 255);
}
