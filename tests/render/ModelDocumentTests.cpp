#include <algorithm>
#include <array>
#include <cstdlib>
#include <iostream>
#include <span>
#include <string_view>

#include <catch2/catch_test_macros.hpp>

#include "assets/model/ModelDecoder.h"
#include "assets/model/ModelEncoder.h"
#include "graphics/model/ModelCompiler.h"
#include "graphics/model/ModelDocumentBuilder.h"
#include "graphics/model/ModelReader.h"
#include "graphics/model/ModelWriter.h"
#include "graphics/model/TriangulateFace.h"
#include "storage/cache/Cache.h"

namespace {
using namespace eld::graphics;

std::span<const std::uint8_t> bytes(std::string_view text) {
    return {reinterpret_cast<const std::uint8_t*>(text.data()), text.size()};
}
}

TEST_CASE("Editable mesh preserves polygon topology, UV seams and monotonic identities", "[model][document]") {
    auto document = ModelReader{}.read(bytes(
        "o concave\nv 0 0 0\nv 3 0 0\nv 3 3 0\nv 1 1 0\nv 0 3 0\n"
        "vt 0 0\nvt 1 0\nvn 0 0 1\nf 1/1/1 2 3 4 5\nf -5/2/1 -1 -2\n"), ModelFileFormat::Obj);
    auto& mesh = document.meshes.begin()->second;
    const auto first = mesh.faces.begin();
    const auto second = std::next(first);
    REQUIRE(first->second.corners.size() == 5);
    CHECK(triangulateFace(mesh, first->second).size() == 3);
    REQUIRE(first->second.corners.front().vertex == second->second.corners.front().vertex);
    CHECK(first->second.corners.front().uv->x == 0);
    CHECK(second->second.corners.front().uv->x == 1);
    CHECK(mesh.facesAt(first->second.corners.front().vertex).size() == 2);
    CHECK(mesh.connectedComponents().size() == 1);
    CHECK(mesh.boundaryEdges().size() == 4);
    const auto edge = first->second.corners.front().edge;
    CHECK(mesh.facesUsing(edge) == std::vector{first->first});

    const auto exported = ModelWriter{}.writeObj(document);
    CHECK(ModelWriter{}.writeObj(ModelReader{}.read(bytes(exported), ModelFileFormat::Obj)) == exported);
    const auto removed = second->first;
    mesh.faces.erase(removed);
    document.rebuildEdges(mesh);
    CHECK(mesh.edges.contains(edge));
    CHECK(document.allocateId() > removed);
    document.validate();

    first->second.corners.front().edge = 0;
    CHECK_THROWS_AS(document.validate(), std::invalid_argument);
}

TEST_CASE("ModelDocument validates shared instances, invalid parents and skin references", "[model][document]") {
    ModelDocument empty;
    CHECK_NOTHROW(empty.validate());
    auto document = ModelReader{}.read(bytes("v 0 0 0\nv 4 0 0\nv 0 4 0\nf 1 2 3\n"), ModelFileFormat::Obj);
    const auto root = document.nodes.begin()->first;
    const auto child = document.allocateId();
    document.nodes[child] = document.nodes.at(root);
    document.nodes[child].parent = root;
    document.nodes[child].local = eld::math::Mat4::translation({8, 0, 0});
    const auto model = ModelCompiler{}.compile(document);
    REQUIRE(model.faces.size() == 2);
    CHECK(model.vertices[3].x == 8);
    SECTION("hierarchy cycle") {
        document.nodes[root].parent = child;
        CHECK_THROWS_AS(document.validate(), std::invalid_argument);
    }
    SECTION("bad skin reference") {
        document.skins.emplace(document.allocateId(), model_document::Skin{.mesh = *document.nodes[root].mesh, .skeleton = 0});
        CHECK_THROWS_AS(document.validate(), std::invalid_argument);
    }
}

TEST_CASE("Editing conversion preserves native vertex identity, texture basis and face metadata", "[model][document]") {
    eld::assets::model::Model original{
        .vertices = {{0, 0, 0, 7}, {8, 0, 0, 7}, {0, -8, 0, 9}, {0, 0, 0, 7}},
        .faces = {
            {.a=0, .b=1, .c=2, .color=7, .priority=11, .alpha=123, .renderType=1, .skin=8,
             .textureId=7, .textureMappingIndex=1},
            {.a=3, .b=1, .c=2, .color=0xF800, .skin=2}
        },
        .textureMappings = {{0, 1, 2}, {3, 1, 2}}
    };
    const auto document = ModelDocumentBuilder{}.build(original);
    const auto restored = ModelCompiler{}.compile(document);
    REQUIRE(restored == original);
    CHECK(eld::assets::model::ModelDecoder{}.decode(eld::assets::model::ModelEncoder{}.encode(restored)) == original);
}

TEST_CASE("Native model corpus round trips through the editable document", "[model][document][native]") {
    const auto* cache = std::getenv("ELDORIA_ASSET_TEST_CACHE");
    if (!cache || !*cache) {
        SKIP("Set ELDORIA_ASSET_TEST_CACHE to the native review cache");
    }
    const auto models = eld::cache::Cache(cache).open(eld::cache::IndexId::Models);
    const auto entries = models.list();
    REQUIRE_FALSE(entries.empty());
    for (const auto& entry : entries) {
        CAPTURE(entry.fileId);
        const auto native = eld::assets::model::ModelDecoder{}.decode(models.get(entry.fileId).decodedBytes());
        const auto document = ModelDocumentBuilder{}.build(native);
        REQUIRE(ModelCompiler{}.compile(document) == native);
    }
    std::cout << "Round-tripped " << entries.size() << " native models through ModelDocument\n";
}
