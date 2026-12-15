#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <utility>

#include "archive/ArchiveWriter.h"
#include "model/ModelLibrary.h"
#include "render/backend/software/SoftwareRenderer.h"
#include "render/texture/TextureManager.h"

using namespace eld::render;

namespace {

Model triangle() {
    Model model;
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

TEST_CASE("The model library shares native IDs and publishes transient models independently") {
    namespace fs = std::filesystem;
    auto pattern = (fs::temp_directory_path() / "eldoria-model-test-XXXXXX").string();
    const auto* directory = ::mkdtemp(pattern.data());
    REQUIRE(directory != nullptr);
    struct TemporaryCache {
        fs::path root;

        ~TemporaryCache() {
            std::error_code error;
            fs::remove_all(root, error);
        }
    } cacheDirectory{directory};

    REQUIRE(std::ofstream(cacheDirectory.root / "main_file_cache.dat").is_open());
    for (int index = 0; index < 5; ++index) {
        const auto name = "main_file_cache.idx" + std::to_string(index);
        REQUIRE(std::ofstream(cacheDirectory.root / name).is_open());
    }

    using eld::binary::CompressionType;
    const eld::cache::Cache cache(cacheDirectory.root);
    auto config = cache.open(eld::cache::IndexId::Config);
    const auto archive = eld::archive::ArchiveWriter{}.serialize();
    for (std::uint16_t id = 0; id <= 6; ++id) {
        REQUIRE(config.create({archive, CompressionType::None}) == id);
    }

    auto nativeModels = cache.open(eld::cache::IndexId::Models);
    // An 18-byte zero footer is a valid native model with empty geometry.
    const auto id = nativeModels.create({std::vector<std::uint8_t>(18), CompressionType::None});
    const eld::model::ModelStore store(cache);
    const eld::texture::TextureLoader textureLoader(cache);
    TextureManager textures;
    eld::graphics::TextureSystem textureSystem(textureLoader, textures);
    eld::graphics::ModelLibrary library(store, textureSystem);

    auto native = library.get(id);
    REQUIRE(native);
    CHECK_FALSE(native->bounds.has_value());
    CHECK(library.get(id) == native);
    const std::weak_ptr<const Model> nativeLifetime = native;
    native.reset();
    REQUIRE_FALSE(nativeLifetime.expired());

    auto modified = store.get(id);
    modified.vertices = {{-1, 0, 0}, {2, 0, 0}, {0, 3, 0}};
    modified.faces = {{.b = 1, .c = 2}};
    const auto transient = library.create(modified);
    REQUIRE(transient->bounds);
    CHECK(transient->bounds->minimum.x == -1.0f);
    CHECK(transient->bounds->maximum.x == 2.0f);
    CHECK(transient->bounds->minimum.y == -3.0f);
    CHECK(library.create(modified) != transient);
    CHECK(library.get(id) == nativeLifetime.lock());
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

TEST_CASE("Each render object keeps its shared model alive") {
    RenderObject first{Model::create(triangle()), {}};
    RenderObject second = first;
    const std::weak_ptr<const Model> model = first.model;

    first = {};
    CHECK_FALSE(model.expired());
    CHECK(second.model == model.lock());
    second = {};
    CHECK(model.expired());
}

TEST_CASE("Malformed geometry fails before model publication") {
    auto model = triangle();

    model.meshes[0].indices[0] = 3;
    CHECK_THROWS_AS(Model::create(model), std::invalid_argument);
    model.meshes[0].indices[0] = 0;

    model.meshes[0].sections[0].indexCount = 6;
    CHECK_THROWS_AS(Model::create(model), std::invalid_argument);
    model.meshes[0].sections[0].indexCount = 3;

    model.meshes[0].sections[0].materialIndex = 1;
    CHECK_THROWS_AS(Model::create(model), std::invalid_argument);

    model.meshes[0].sections[0].materialIndex = 0;
    model.meshes[0].indices.push_back(0);
    CHECK_THROWS_AS(Model::create(model), std::invalid_argument);
    model.meshes[0].indices.pop_back();

    model.meshes[0].vertices[0].position.x = std::numeric_limits<float>::infinity();
    CHECK_FALSE(Model::create(model)->bounds.has_value());

    TextureManager textures;
    CHECK_THROWS_AS(textures.create({0, 1, {}}), std::invalid_argument);
    CHECK_THROWS_AS(textures.create({1, 1, {255, 255, 255}}), std::invalid_argument);
    CHECK(textures.size() == 0);
}

TEST_CASE("Only referenced model variants survive publication of a scene") {
    auto direct = Model::create(triangle());
    auto batched = Model::create(triangle());
    const std::weak_ptr<const Model> directLifetime = direct;
    const std::weak_ptr<const Model> batchedLifetime = batched;
    RenderScene scene;
    scene.objects = {{direct, {}}, {direct, {}}, {Model::create(*batched), {}}};

    direct.reset();
    batched.reset();
    CHECK_FALSE(directLifetime.expired());
    CHECK(batchedLifetime.expired());
    scene.objects.clear();
    CHECK(directLifetime.expired());
}

TEST_CASE("Software scenes return CPU pixels and depth from shared models") {
    TextureManager textures;
    const auto red = textures.create({1, 1, {255, 0, 0, 255}});

    auto model = triangle();
    auto& mesh = model.meshes.front();
    mesh.vertices[0].position = {-1.0f, -1.0f, 3.0f};
    mesh.vertices[1].position = {1.0f, -1.0f, 3.0f};
    mesh.vertices[2].position = {0.0f, 1.0f, 3.0f};
    mesh.sections.front().depthBias = -0.25f;
    model.materials.front().texture = red;

    RenderScene scene;
    scene.camera.viewportWidth = 32;
    scene.camera.viewportHeight = 32;
    scene.objects.push_back({Model::create(std::move(model)), {}});
    const SoftwareRenderer renderer;
    const ColorPixel transparent{0, 0, 0, 0};
    const auto frame = renderer.render(scene, textures, transparent);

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
    const auto untextured = renderer.render(scene, textures, transparent);
    const auto untexturedCenter = untextured.color().at(16, 16);
    CHECK(untexturedCenter.red >= 254);
    CHECK(untexturedCenter.green >= 254);
    CHECK(untexturedCenter.blue >= 254);

    scene.objects.front().model.reset();
    const auto empty = renderer.render(scene, textures, transparent);
    CHECK(empty.color().at(16, 16).alpha == 0);
    CHECK(frame.color().at(16, 16).green == 0);
}
