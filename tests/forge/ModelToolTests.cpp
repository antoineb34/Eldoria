#include <algorithm>
#include <fstream>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "../support/CacheFixture.h"
#include "archive/ArchiveHashes.h"
#include "archive/ArchiveWriter.h"
#include "assets/model/ModelDecoder.h"
#include "assets/model/ModelEncoder.h"
#include "command/CommandReader.h"
#include "command/CommandWriter.h"
#include "graphics/model/ModelDocumentBuilder.h"
#include "model/ModelOperations.h"
#include "model/ModelSession.h"

namespace {
using namespace eld;
using namespace eld::forge;
namespace native = assets::model;

struct ToolCache {
    test::CacheFixture fixture;
    cache::Cache cache = fixture.cache();

    ToolCache() {
        using archive::hashName;
        REQUIRE(std::ofstream(fixture.root() / ".asset-pipeline-copy"));
        auto config = cache.open(cache::IndexId::Config);
        constexpr auto raw = binary::CompressionType::None;
        for (unsigned i = 0; i < 5; ++i) REQUIRE(config.create({{0}, raw}) == i);
        const archive::ArchiveWriter metadata{{{hashName("model_version"), {}}, {hashName("model_crc"), {}},
                                                {hashName("model_index"), {}}}};
        REQUIRE(config.create({metadata.serialize(), raw}) == 5);
        const archive::ArchiveWriter textures{
            {{hashName("index.dat"), {0, 1, 0, 1, 2, 255, 255, 255, 0, 0, 0, 1, 0, 1, 0}},
             {hashName("0.dat"), {0, 0, 1}}}};
        REQUIRE(config.create({textures.serialize(), raw}) == 6);
    }
};

native::Model texturedTriangle() {
    return {{{0, 0, 0}, {16, 0, 0}, {0, 0, 16}},
            {{.a = 0, .b = 1, .c = 2, .color = 0, .textureId = 0, .textureMappingIndex = 0}},
            {{0, 1, 2}}};
}

TEST_CASE("Typed mesh tools and replayed commands yield the same editable UVs and native geometry",
          "[forge][model-tools]") {
    ToolCache fixture;
    const NamedGeometry plane{"Panel"};
    const CommandSequence tools{ModelTarget{NewModel{}}, {
        ModelCommand{AddPrimitive{PrimitiveKind::Plane, "Panel"}},
        ModelCommand{SelectGeometry{"top", plane, ElementKind::Face, AllGeometry{}}},
        ModelCommand{TransformGeometry{"top", TranslateGeometry{{0, 4, 0}}}},
        ModelCommand{ProjectFaceUvs{"top", 1, 16}},
        ModelCommand{TransformFaceUvs{"top", {0.5f, 0.5f}}},
        ModelCommand{CreateModelMaterial{"White"}},
        ModelCommand{AssignModelMaterial{"top", std::string{"White"}}},
        ModelCommand{RetextureFaces{"top", 0}},
        ModelCommand{TriangulateFaces{"top"}}
    }};
    const auto canonical = CommandWriter{}.write(tools);
    const auto replay = CommandReader{}.read(canonical);
    REQUIRE(CommandWriter{}.write(replay) == canonical);
    ModelSession manual(fixture.cache, NewModel{});
    ModelSession agent(fixture.cache, NewModel{});
    manual.execute(tools);
    agent.execute(replay);
    const auto expected = manual.compileWithReport().model;
    const auto encoded = native::ModelEncoder{}.encode(expected);
    CHECK(native::ModelEncoder{}.encode(agent.compileWithReport().model) == encoded);
    const auto restored = graphics::ModelDocumentBuilder{}.build(native::ModelDecoder{}.decode(encoded));
    REQUIRE(restored.meshes.at(0).faces.size() == 2);
    for (const auto& face : restored.meshes.at(0).faces) {
        REQUIRE(face.textureProjection);
        for (const auto& corner : face.corners) {
            const auto& vertices = restored.meshes.at(0).vertices;
            const auto vertex = std::ranges::find(vertices, corner.vertex, &graphics::model::Vertex::id);
            REQUIRE(vertex != vertices.end());
            CHECK(vertex->position.y == 4);
            REQUIRE(corner.uv);
            CHECK(corner.uv->x == vertex->position.z / 16 + 0.5f);
            CHECK(corner.uv->y == vertex->position.x / 16 + 0.5f);
        }
    }
    REQUIRE(agent.undo());
    CHECK(agent.draft().document.meshes.empty());
    CHECK_FALSE(agent.undo());
    REQUIRE(agent.redo());
    CHECK(agent.compileWithReport().model == expected);
}

TEST_CASE("Mesh duplication keeps the node transform and can merge back without moving vertices",
          "[forge][model-tools]") {
    ToolCache fixture;
    ModelSession session(fixture.cache, NewModel{});
    session.execute(AddPrimitive{PrimitiveKind::Cube, "Block"});
    const auto node = session.draft().document.nodes.front().id;
    session.execute(SetNodeTransform{node, {20, 12, 4}, {0, 90, 0}, {2, 1, 1}});
    const auto source = session.compileWithReport().model;
    session.execute(DuplicateModelMesh{std::string{"Block"}, "Other"});
    const auto both = session.compileWithReport().model;
    REQUIRE(both.vertices.size() == 2 * source.vertices.size());
    for (std::size_t i = 0; i < source.vertices.size(); ++i)
        CHECK(both.vertices[i + source.vertices.size()] == source.vertices[i]);
    session.execute(MergeModelMeshes{std::string{"Block"}, std::string{"Other"}});
    CHECK(session.draft().document.meshes.size() == 1);
    CHECK(session.compileWithReport().model == both);
    REQUIRE(session.undo());
    CHECK(session.draft().document.meshes.size() == 2);
}

TEST_CASE("Native model edits reject missing textures and preserve unused UVs until conversion",
          "[forge][model-tools]") {
    ToolCache fixture;
    const auto source = texturedTriangle();
    ModelSession session(fixture.cache, NewModel::copyOf(source));
    session.execute(SelectGeometry{"face", std::string{"Cache mesh"}, ElementKind::Face, AllGeometry{}});
    REQUIRE(session.compileWithReport().model == source);

    SECTION("Unresolved assignments fail even on faces imported from native data") {
        session.execute(RetextureFaces{"face", 999});
        CHECK_FALSE(session.validate().valid());
        CHECK_THROWS_AS(session.compileWithReport(), ForgeError);
        session.execute(RetextureFaces{"face", 0});
        CHECK(session.compileWithReport().model == source);
    }
    SECTION("Changing material on a native face preserves editable coordinates") {
        session.execute(CreateModelMaterial{"White"});
        session.execute(AssignModelMaterial{"face", std::string{"White"}});
        CHECK_FALSE(session.validate().valid());
        const auto compiled = session.compileWithReport({.dropNonNativeAttributes = true});
        CHECK_FALSE(compiled.model.faces.front().textureId);
        const auto& face = session.draft().document.meshes.front().faces.front();
        REQUIRE(face.corners.at(1).uv);
        CHECK(face.corners.at(1).uv->x == 1);
        CHECK_FALSE(face.textureProjection);
        REQUIRE(session.undo());
        CHECK(session.compileWithReport().model == source);
    }
    SECTION("UV rounding is explicit and measured") {
        session.execute(TransformFaceUvs{"face", {1.f / 32, 0}});
        CHECK_FALSE(session.validate().valid());
        CHECK_FALSE(session.validate({.maxUvError = 0.01}).valid());
        const auto converted = session.compileWithReport({.maxUvError = 0.04});
        CHECK(converted.report.maxUvError == Catch::Approx(1.0 / 32));
        CHECK_FALSE(session.validate().valid());
        REQUIRE(session.undo());
        CHECK(session.compileWithReport().model == source);
    }
    SECTION("A singular UV transform cannot be silently converted") {
        session.execute(TransformFaceUvs{"face", {}, {0, 1}});
        CHECK_FALSE(session.validate({.dropNonNativeAttributes = true, .maxUvError = 1}).valid());
        REQUIRE(session.undo());
        CHECK(session.compileWithReport().model == source);
    }
}

TEST_CASE("Native UV edits preserve inactive projections and every unedited mapping",
          "[forge][model-tools]") {
    auto model = texturedTriangle();
    model.textureMappings.resize(64, {0, 1, 2});
    model.faces.push_back(model.faces.front());
    model.faces.back().textureMappingIndex = 63;
    auto document = graphics::ModelDocumentBuilder{}.build(model);
    const graphics::ModelCompiler compiler;
    REQUIRE(compiler.compile(document) == model);
    auto& face = document.meshes.front().faces.front();

    SECTION("Editing a full table moves the displaced projection outside the addressable slots") {
        for (auto& corner : face.corners) corner.uv->x += 1;
        const auto edited = compiler.compile(document);
        REQUIRE(edited.textureMappings.size() == 65);
        CHECK(edited.textureMappings.back() == model.textureMappings.front());
        CHECK(edited.faces.at(1) == model.faces.at(1));
        REQUIRE(edited.faces.at(0).textureMappingIndex);
        CHECK(*edited.faces.at(0).textureMappingIndex < 64);
        const auto reopened = graphics::ModelDocumentBuilder{}.build(
            native::ModelDecoder{}.decode(native::ModelEncoder{}.encode(edited)));
        CHECK(reopened.meshes.front().faces.at(0).corners.front().uv->x == 1);
        CHECK(reopened.meshes.front().faces.at(1).corners.front().uv->x == 0);
    }
    SECTION("A recorded basis cannot silently replace a partial UV edit") {
        face.corners[0].uv->x += 1;
        face.corners[1].uv.reset();
        CHECK_THROWS_AS(compiler.compile(document), graphics::ModelCompileError);
    }
}

}
