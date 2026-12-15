#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <future>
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
    const std::vector<std::uint8_t> nativeTriangle{
        0, 1, 3,                      // Vertex coordinate flags.
        1, 7, 3, 4, 5, 12,           // Face type, face skin, vertex skins, face alpha.
        64, 65, 65, 0x12, 0x34,      // Face index deltas and colour.
        66, 62, 67,                  // X and Y deltas.
        0, 3, 0, 1, 0, 0, 4, 1, 1, 1, 0, 2, 0, 1, 0, 0, 0, 3
    };
    const auto id = nativeModels.create({nativeTriangle, CompressionType::None});
    fs::resize_file(cacheDirectory.root / "main_file_cache.idx1", 2 * eld::cache::IndexEntry::TotalSize);
    const auto otherId = nativeModels.create(
        {nativeTriangle, CompressionType::None}, eld::cache::FileIdAllocationPolicy::Append);
    const eld::model::ModelStore store(cache);
    CHECK(store.listIds() == std::vector<std::uint16_t>{0, 2});
    CHECK(store.count() == 2);
    CHECK(store.contains(id));
    CHECK(store.contains(otherId));
    CHECK_FALSE(store.contains(1));
    CHECK(store.find(1) == nullptr);
    CHECK_THROWS_AS(store.data(1), std::runtime_error);

    const auto& source = store.data(id);
    CHECK(store.find(id) == &source);
    const auto& [vertices, faces, mappings] = source;
    REQUIRE(vertices.size() == 3);
    CHECK(vertices[1].x == 2);
    CHECK(vertices[2].x == 0);
    CHECK(vertices[2].y == 3);
    CHECK(vertices[2].skin == 5);
    REQUIRE(faces.size() == 1);
    CHECK(faces[0].a == 0);
    CHECK(faces[0].b == 1);
    CHECK(faces[0].c == 2);
    CHECK(faces[0].color == 0x1234);
    CHECK(faces[0].priority == 4);
    CHECK(faces[0].alpha == 12);
    CHECK(faces[0].skin == 7);
    CHECK(mappings.empty());

    const eld::texture::TextureStore textureStore(cache);
    TextureManager textures;
    eld::graphics::TextureSystem textureSystem(textureStore, textures);
    eld::graphics::ModelLibrary library(store, textureSystem);

    auto first = std::async(std::launch::async, [&] { return library.get(id); });
    auto second = std::async(std::launch::async, [&] { return library.get(id); });
    auto native = first.get();
    auto shared = second.get();
    REQUIRE(native);
    REQUIRE(native->bounds);
    CHECK(native->bounds->maximum.x == 2);
    CHECK(native->bounds->minimum.y == -3);
    REQUIRE(shared == native);
    const std::weak_ptr<const Model> nativeLifetime = native;
    RenderObject object{native, {}};
    native.reset();
    shared.reset();
    REQUIRE_FALSE(nativeLifetime.expired());
    CHECK(library.get(id) == object.model);
    object.model.reset();
    REQUIRE(nativeLifetime.expired());

    const auto rebuilt = library.get(id);
    REQUIRE(rebuilt->bounds);
    CHECK(rebuilt->bounds->maximum.x == 2);
    CHECK(rebuilt->bounds->minimum.y == -3);
    CHECK(nativeLifetime.owner_before(rebuilt) != rebuilt.owner_before(nativeLifetime));

    auto modified = source;
    modified.vertices = {{-1, 0, 0}, {2, 0, 0}, {0, 3, 0}};
    modified.faces = {{.b = 1, .c = 2}};
    const auto transient = library.create(modified);
    REQUIRE(transient->bounds);
    CHECK(transient->bounds->minimum.x == -1.0f);
    CHECK(transient->bounds->maximum.x == 2.0f);
    CHECK(transient->bounds->minimum.y == -3.0f);
    CHECK(library.create(modified) != transient);
    CHECK(library.get(id) == rebuilt);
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
