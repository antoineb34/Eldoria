#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <bit>
#include <numbers>

#include "map/DeduplicateVertices.h"
#include "map/LocationBatchBuilder.h"
#include "map/ScenePicker.h"
#include "render/camera/LitWorldCamera.h"

namespace {
using namespace eld::graphics;
using namespace eld::render;
using eld::math::Vec3;

TEST_CASE("Static vertex compaction preserves seams and expanded triangles") {
    const RenderVertex first{{1, 2, 3}, {0, 1, 0}, {0, 1}, {1, 1, 1, 1}};
    auto uvSeam = first;
    uvSeam.uv.x = -0.0f;
    auto normalSeam = first;
    normalSeam.normal = {1, 0, 0};
    auto colourSeam = first;
    colourSeam.color.y = 0.5f;
    RenderMesh mesh{{first, uvSeam, first, normalSeam, colourSeam, first},
                    {0, 1, 2, 3, 4, 5}, {{0, 3, 0}, {3, 3, 1}}};
    const auto original = mesh;
    deduplicateVertices(mesh);

    REQUIRE(mesh.vertices.size() == 4);
    REQUIRE(mesh.indices.size() == original.indices.size());
    REQUIRE(mesh.sections.size() == original.sections.size());
    for (std::size_t i = 0; i < mesh.indices.size(); ++i) {
        using Bits = std::array<std::uint32_t, 12>;
        CHECK(std::bit_cast<Bits>(mesh.vertices[mesh.indices[i]]) ==
              std::bit_cast<Bits>(original.vertices[original.indices[i]]));
    }
    CHECK(mesh.sections[1].firstIndex == 3);
    CHECK(mesh.sections[1].indexCount == 3);
    CHECK(mesh.sections[1].materialIndex == 1);
}

Camera camera() {
    Camera view;
    view.viewportWidth = 600;
    view.viewportHeight = 400;
    view.nearPlane = 1.0f;
    view.farPlane = 100.0f;
    return view;
}

ModelResource panel(AlphaMode alpha = AlphaMode::Opaque) {
    ModelResource model;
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

TEST_CASE("Scene geometry wins by rendered depth across camera rotations and viewport sizes") {
    ModelManager models;
    TextureManager textures;
    const auto wall = models.create(panel());
    auto cam = camera();
    ScenePicker picker;
    const float quarterTurn = std::numbers::pi_v<float> * 0.5f;
    for (int heading = 0; heading < 4; ++heading) {
        cam.rotation.y = heading * quarterTurn;
        for (const int scale : {1,2}) {
            cam.viewportWidth = 600 * scale;
            cam.viewportHeight = 400 * scale;
            // The two instances share a model and overlap at the tested point.
            // Their vertical extent puts the hit well above their placement tiles.
            const auto direction = opengl::buildLitWorldCamera(cam).forward;
            Transform behind;
            behind.position = direction * 8;
            behind.rotation.y = cam.rotation.y;
            behind.scale = {-1, 1, 2};
            Transform front = behind;
            front.position = direction * 4;
            const RenderScene scene{cam, {{wall, behind}, {wall, front}}};
            const auto pixel = project(cam, front.position + Vec3{0, 2, 0});
            const auto hit = picker.pick(scene, models, textures, pixel.x, pixel.y);
            REQUIRE(hit);
            CHECK(hit->objectIndex == 1);
            CHECK(hit->depth == Catch::Approx(4.0f));
            CHECK_FALSE(picker.pick(scene, models, textures, -1, pixel.y));
        }
    }
}

TEST_CASE("Scene picking respects visibility, stale handles, clip depth, and alpha holes") {
    ModelManager models;
    TextureManager textures;
    const ScenePicker picker;
    const auto opaque = models.create(panel());
    auto maskedPanel = panel(AlphaMode::Masked);
    maskedPanel.materials.front().texture = textures.create({2, 1, {255,255,255,0, 255,255,255,255}});
    const auto mask = models.create(std::move(maskedPanel));
    const auto stale = models.create(panel());
    models.destroy(stale);

    RenderScene scene{camera(), {
        {opaque, {{0, -2, -8}}},
        {mask, {{0, -2, -4}}},
        {opaque, {{0, -2, -0.5f}}},
        {opaque, {{0, -2, -2}}, false},
        {stale, {{0, -2, -2}}}
    }};
    const auto throughHole = project(scene.camera, {-0.1f, 0, -4});
    const auto solid = project(scene.camera, {0.1f, 0, -4});
    const auto far = picker.pick(scene, models, textures, throughHole.x, throughHole.y);
    REQUIRE(far);
    CHECK(far->objectIndex == 0);
    const auto near = picker.pick(scene, models, textures, solid.x, solid.y);
    REQUIRE(near);
    CHECK(near->objectIndex == 1);
    scene.camera.farPlane = 7.0f;
    CHECK_FALSE(picker.pick(scene, models, textures, throughHole.x, throughHole.y));
}

TEST_CASE("Batched same-definition placements retain separate triangle ranges across a region seam") {
    ModelManager models;
    TextureManager textures;
    const auto model = models.create(panel());
    const std::vector<PlacedLocation> west = {{5, {model, {{63.5f, -2, -4}}}}};
    const std::vector<PlacedLocation> east = {
        {3, {model, {{0.5f, -2, -4}}}},
        {4, {model, {{1.5f, -2, -4}}}}
    };
    auto left = LocationBatchBuilder{}.build(west, models);
    auto right = LocationBatchBuilder{}.build(east, models);
    REQUIRE(left.batches.size() == 1);
    REQUIRE(right.batches.size() == 1);
    const auto& ranges = right.batches.front().placements;
    REQUIRE(ranges.size() == 2);
    CHECK(ranges[0].firstIndex == 0);
    CHECK(ranges[0].locationIndex == 3);
    CHECK(ranges[1].firstIndex == 6);
    CHECK(ranges[1].locationIndex == 4);

    RenderScene scene{camera(), {
        {models.create(std::move(left.batches.front().model)), {}},
        {models.create(std::move(right.batches.front().model)), {{64, 0, 0}}}
    }};
    scene.camera.position = {64.5f, 0, 0};
    for (int i = 0; i < 3; ++i) {
        const auto pixel = project(scene.camera, {63.5f + i, 0, -4});
        const auto hit = ScenePicker{}.pick(scene, models, textures, pixel.x, pixel.y);
        REQUIRE(hit);
        CHECK(hit->objectIndex == (i == 0 ? 0 : 1));
        if (i > 0) {
            const auto& range = ranges[i - 1];
            CHECK(hit->firstIndex >= range.firstIndex);
            CHECK(hit->firstIndex < range.firstIndex + range.indexCount);
        }
    }
}
