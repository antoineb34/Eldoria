#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <stdexcept>
#include <utility>

#include "render/backend/software/SoftwareRenderer.h"
#include "render/model/ModelManager.h"
#include "render/model/OwnedModels.h"
#include "render/texture/TextureManager.h"

using namespace eld::render;

namespace {

ModelResource triangle() {
    ModelResource model;
    auto& mesh = model.meshes.emplace_back();
    mesh.vertices.resize(3);
    mesh.indices = {0, 1, 2};
    mesh.sections.push_back({0, 3, 0});
    model.materials.emplace_back();
    return model;
}

TextureResource pixel() {
    return {1, 1, {255, 255, 255, 255}};
}

}

TEST_CASE("Recycled model slots reject earlier generations") {
    ModelManager models;
    const auto old = models.create(triangle());
    models.destroy(old);
    const auto replacement = models.create(triangle());

    REQUIRE(replacement.index == old.index);
    REQUIRE(replacement.generation != old.generation);
    CHECK(models.find(old) == nullptr);
    CHECK_THROWS_AS(models.get(old), std::out_of_range);
    CHECK_THROWS_AS(models.destroy(old), std::out_of_range);
    CHECK(models.isValid(replacement));
    CHECK(models.size() == 1);
}

TEST_CASE("Recycled texture slots reject earlier generations") {
    TextureManager textures;
    const auto old = textures.create(pixel());
    textures.destroy(old);
    const auto replacement = textures.create(pixel());

    REQUIRE(replacement.index == old.index);
    REQUIRE(replacement.generation != old.generation);
    CHECK(textures.find(old) == nullptr);
    CHECK_THROWS_AS(textures.get(old), std::out_of_range);
    CHECK_THROWS_AS(textures.destroy(old), std::out_of_range);
    CHECK(textures.isValid(replacement));
    CHECK(textures.size() == 1);
}

TEST_CASE("A model owner retires only its own resources") {
    ModelManager models;
    const auto borrowed = models.create(triangle());
    OwnedModels owner(models);
    const auto retired = owner.create(triangle());
    owner.retire(retired);
    const auto kept = owner.create(triangle());
    owner.retire(retired);
    owner.retire(borrowed);

    {
        OwnedModels moved(std::move(owner));
        owner.clear();
        REQUIRE(models.isValid(kept));
        REQUIRE(models.size() == 2);
    }

    CHECK_FALSE(models.isValid(kept));
    CHECK(models.isValid(borrowed));
    CHECK(models.size() == 1);
}

TEST_CASE("Malformed resources fail before occupying a handle slot") {
    ModelManager models;
    auto model = triangle();

    model.meshes[0].indices[0] = 3;
    CHECK_THROWS_AS(models.create(model), std::invalid_argument);
    model.meshes[0].indices[0] = 0;

    model.meshes[0].sections[0].indexCount = 6;
    CHECK_THROWS_AS(models.create(model), std::invalid_argument);
    model.meshes[0].sections[0].indexCount = 3;

    model.meshes[0].sections[0].materialIndex = 1;
    CHECK_THROWS_AS(models.create(model), std::invalid_argument);
    CHECK(models.size() == 0);

    TextureManager textures;
    CHECK_THROWS_AS(textures.create({0, 1, {}}), std::invalid_argument);
    CHECK_THROWS_AS(textures.create({1, 1, {255, 255, 255}}), std::invalid_argument);
    CHECK(textures.size() == 0);
}

TEST_CASE("Only directly used model variants transfer to the scene lifetime") {
    ModelManager models;
    OwnedModels variants(models);
    OwnedModels scene(models);
    const auto direct = variants.create(triangle());
    const auto batched = variants.create(triangle());

    variants.transfer(direct, scene);
    variants.transfer(direct, scene);
    variants.clear();

    CHECK(models.isValid(direct));
    CHECK_FALSE(models.isValid(batched));
    CHECK(models.size() == 1);
    scene.clear();
    CHECK(models.size() == 0);
}

TEST_CASE("Software scenes return CPU pixels and depth from live resource handles") {
    ModelManager models;
    TextureManager textures;
    const auto red = textures.create({1, 1, {255, 0, 0, 255}});

    auto model = triangle();
    auto& mesh = model.meshes.front();
    mesh.vertices[0].position = {-1.0f, -1.0f, 3.0f};
    mesh.vertices[1].position = {1.0f, -1.0f, 3.0f};
    mesh.vertices[2].position = {0.0f, 1.0f, 3.0f};
    mesh.sections.front().depthBias = -0.25f;
    model.materials.front().texture = red;
    const auto handle = models.create(model);

    RenderScene scene;
    scene.camera.viewportWidth = 32;
    scene.camera.viewportHeight = 32;
    scene.objects.push_back({handle, {}});
    const SoftwareRenderer renderer;
    const ColorPixel transparent{0, 0, 0, 0};
    const auto frame = renderer.render(scene, models, textures, transparent);

    REQUIRE(frame.color().width() == 32);
    REQUIRE(frame.color().height() == 32);
    CHECK(frame.color().at(0, 0).alpha == 0);
    const auto center = frame.color().at(16, 16);
    CHECK(center.red >= 254);
    CHECK(center.green == 0);
    CHECK(center.blue == 0);
    CHECK(center.alpha == 255);
    CHECK(frame.depth().at(16, 16) == Catch::Approx(2.75f));

    textures.destroy(red);
    const auto green = textures.create({1, 1, {0, 255, 0, 255}});
    REQUIRE(green.index == red.index);
    const auto untextured = renderer.render(scene, models, textures, transparent);
    const auto untexturedCenter = untextured.color().at(16, 16);
    CHECK(untexturedCenter.red >= 254);
    CHECK(untexturedCenter.green >= 254);
    CHECK(untexturedCenter.blue >= 254);

    models.destroy(handle);
    REQUIRE(models.create(std::move(model)).index == handle.index);
    const auto empty = renderer.render(scene, models, textures, transparent);
    CHECK(empty.color().at(16, 16).alpha == 0);
    CHECK(frame.color().at(16, 16).green == 0);
}
