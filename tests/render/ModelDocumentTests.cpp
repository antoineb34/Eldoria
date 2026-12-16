#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <iostream>

#include <catch2/catch_test_macros.hpp>

#include "model/ModelCompiler.h"
#include "model/ModelDecoder.h"
#include "model/ModelDocumentBuilder.h"
#include "model/ModelEncoder.h"
#include "cache/Cache.h"

namespace {
using namespace eld::graphics;
namespace native = eld::assets::model;

ModelDocument polygon() {
    ModelDocument document;
    model::Mesh mesh{.id = document.allocateId()};
    for (const auto point : {eld::math::Vec3{0, 0, 0}, {8, 0, 0}, {8, 8, 0}, {4, 4, 0}, {0, 8, 0}}) {
        mesh.vertices.push_back({document.allocateId(), point});
    }
    model::Face face{.id = document.allocateId()};
    for (const auto& vertex : mesh.vertices) {
        face.corners.push_back({document.allocateId(), vertex.id, 0});
    }
    mesh.faces.push_back(std::move(face));
    connectFaces(document, mesh);
    document.nodes.push_back({.id = document.allocateId(), .mesh = mesh.id});
    document.meshes.push_back(std::move(mesh));
    return document;
}

}

TEST_CASE("Model documents validate stable polygon topology and shared mesh hierarchy", "[model-document]") {
    auto document = polygon();
    const auto& mesh = document.meshes.front();
    const auto originalId = mesh.vertices.front().id;
    const auto triangles = triangulate(mesh, mesh.faces.front());
    CHECK(triangles.size() == 3);

    document.nodes.push_back({.id = document.allocateId(), .transform = {.position = {16, 0, 0}}});
    document.nodes.push_back({.id = document.allocateId(), .parent = document.nodes[1].id, .mesh = mesh.id});
    document.validate();
    const auto first = ModelCompiler{}.compile(document);
    REQUIRE(first.vertices.size() == 10);
    CHECK(first.faces.size() == 6);
    CHECK(first.vertices[5].x == 16);
    CHECK(ModelCompiler{}.compile(document) == first);
    CHECK(mesh.vertices.front().id == originalId);

    SECTION("cycle") {
        document.nodes[1].parent = document.nodes[2].id;
        CHECK_THROWS_AS(document.validate(), ModelCompileError);
    }
    SECTION("wrong next edge") {
        auto& face = document.meshes.front().faces.front();
        face.corners[0].edge = face.corners[2].edge;
        CHECK_THROWS_AS(document.validate(), ModelCompileError);
    }
    SECTION("changed vertex ordering does not alter the corner identity") {
        std::ranges::reverse(document.meshes.front().vertices);
        document.validate();
        CHECK(document.meshes.front().faces.front().corners.front().vertex == originalId);
    }
    SECTION("RGB conversion must be explicit") {
        document.materials.push_back({.id = document.allocateId(), .color = {.13f, .61f, .77f}});
        document.meshes.front().faces.front().material = document.materials.back().id;
        CHECK_THROWS_AS(ModelCompiler{}.compile(document), ModelCompileError);
        CHECK(ModelCompiler{}.compile(document, {.quantizeColor = true}).faces.size() == 6);
    }
    SECTION("empty documents are valid") {
        const ModelDocument empty;
        CHECK_NOTHROW(empty.validate());
        CHECK(ModelCompiler{}.compile(empty) == native::Model{});
    }
}

TEST_CASE("Native document round trips retain distinct vertices, unused texture bases and draw attributes", "[model-document]") {
    const native::Model source{
        {{0, 0, 0, 1}, {16, 0, 0, 1}, {0, 0, 16, 1}, {0, 0, 0, 2}},
        {
            {.a = 0, .b = 1, .c = 2, .color = 8, .priority = 255, .alpha = 17,
             .renderType = 1, .skin = 3, .textureId = 8, .textureMappingIndex = 1},
            {.a = 3, .b = 2, .c = 1, .color = 0xfc00, .skin = 4}
        },
        {{3, 1, 2}, {0, 1, 2}}
    };
    auto document = ModelDocumentBuilder{}.build(source);
    document.validate();
    CHECK(document.meshes.front().vertices.size() == 4);
    const auto compiled = ModelCompiler{}.compile(document);
    CHECK(compiled == source);
    CHECK(native::ModelDecoder{}.decode(native::ModelEncoder{}.encode(compiled)) == source);
    document.meshes.front().vertices.front().position.x = 1;
    CHECK(ModelCompiler{}.compile(document).vertices.front().x == 1);
}

TEST_CASE("Every fixture model round trips through editable topology and native compilation", "[model-document][native-fixtures]") {
    namespace fs = std::filesystem;
    std::vector<fs::path> caches;
    if (const auto* root = std::getenv("ELDORIA_REVIEW_FIXTURES")) {
        for (const auto& entry : fs::recursive_directory_iterator(root)) {
            if (entry.is_regular_file() && entry.path().filename() == "main_file_cache.idx0") {
                caches.push_back(entry.path().parent_path());
            }
        }
        REQUIRE(caches.size() == 33);
    } else if (const auto* cache = std::getenv("ELDORIA_ASSET_TEST_CACHE")) {
        caches.emplace_back(cache);
    } else {
        SKIP("Set ELDORIA_REVIEW_FIXTURES to the native fixture directory");
    }
    std::ranges::sort(caches);
    std::size_t total = 0;
    std::size_t exact = 0;
    for (const auto& root : caches) {
        const auto cache = eld::cache::Cache(root).open(eld::cache::IndexId::Models);
        for (const auto& entry : cache.list()) {
            CAPTURE(root, entry.fileId);
            const native::ModelDecoder decoder;
            const native::ModelEncoder encoder;
            const auto payload = cache.get(entry.fileId).decodedBytes();
            const auto source = decoder.decode(payload);
            const auto rebuilt = ModelCompiler{}.compile(ModelDocumentBuilder{}.build(source));
            REQUIRE(rebuilt == source);
            const auto encoded = encoder.encode(rebuilt);
            REQUIRE(decoder.decode(encoded) == source);
            REQUIRE(encoder.encode(decoder.decode(encoded)) == encoded);
            ++total;
            exact += encoded == payload;
        }
    }
    std::cout << "Editable native model round trips: " << total << " across " << caches.size()
              << " caches, " << exact << " with original payload bytes\n";
}
