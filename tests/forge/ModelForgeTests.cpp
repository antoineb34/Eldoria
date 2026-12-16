#include <algorithm>
#include <array>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <limits>
#include <span>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include "archive/ArchiveReader.h"
#include "archive/ArchiveHashes.h"
#include "archive/ArchiveWriter.h"
#include "command/CommandExecutor.h"
#include "command/CommandReader.h"
#include "command/CommandWriter.h"
#include "model/ModelEncoder.h"
#include "model/ModelLibrary.h"
#include "model/ModelReader.h"
#include "model/ModelWriter.h"
#include "model/ModelSession.h"
#include "model/TriangulateFace.h"
#include "render/backend/software/SoftwareRenderer.h"

namespace {
using namespace eld;
using namespace eld::forge;
namespace op = eld::forge::model_command;
using graphics::ModelElementId;

class Copy {
public:
    Copy() {
        auto name = (std::filesystem::temp_directory_path() / "eldoria-model-forge-XXXXXX").string();
        const auto* path = ::mkdtemp(name.data());
        REQUIRE(path);
        root = path;
        REQUIRE(std::ofstream(root / "main_file_cache.dat", std::ios::binary));
        REQUIRE(std::ofstream(root / ".asset-pipeline-copy"));
        for (int i = 0; i < 5; ++i) {
            REQUIRE(std::ofstream(root / ("main_file_cache.idx" + std::to_string(i)), std::ios::binary));
        }
        auto config = cache::Cache(root).open(cache::IndexId::Config);
        using archive::hashName;
        constexpr auto uncompressed = binary::CompressionType::None;
        for (int i = 0; i < 5; ++i) {
            REQUIRE(config.create({{0}, uncompressed}) == i);
        }
        const archive::ArchiveWriter metadata(std::vector<archive::ArchiveMember>{
            {hashName("model_version"), {}}, {hashName("model_crc"), {}}, {hashName("model_index"), {}},
            {hashName("unrelated.dat"), {1, 2, 3}}
        });
        REQUIRE(config.create({metadata.serialize(), uncompressed}) == 5);
        REQUIRE(config.create({archive::ArchiveWriter{}.serialize(), uncompressed}) == 6);
    }

    ~Copy() {
        std::error_code error;
        std::filesystem::remove_all(root, error);
    }

    std::filesystem::path root;
};

constexpr std::string_view Building = R"({
  "format":"eldoria.forge","version":1,"target":{"type":"model.new"},"commands":[
    {"type":"model.primitive.cube","size":[8,4,8],"save_as":"base"},
    {"type":"model.select.bounds","mesh":"base","element":"face","minimum":[-4,2,-4],"maximum":[4,2,4],"save_as":"top"},
    {"type":"model.topology.extrude","selection":"top","displacement":[0,4,0],"save_as":"roof"},
    {"type":"model.transform.scale","target":"roof","factors":[0.5,1,0.5],"save_as":"tapered"},
    {"type":"model.material.create","colour":[0.5,0.25,0.125],"save_as":"wood"},
    {"type":"model.material.assign","selection":"tapered","material":"wood"},
    {"type":"model.select.bounds","mesh":"base","element":"vertex","minimum":[-4,-2,-4],"maximum":[-4,-2,-4],"save_as":"corner"},
    {"type":"model.topology.bevel","selection":"corner","width":1,"save_as":"cap"}
  ]})";
}

TEST_CASE("Forge builds, renders, commits and re-edits an original cache model", "[forge][model][cache]") {
    const auto sequence = CommandReader{}.read(Building);
    const auto encoded = CommandWriter{}.write(sequence);
    const auto restored = CommandReader{}.read(encoded);
    CHECK(CommandWriter{}.write(restored) == encoded);

    const Copy fixture;
    const cache::Cache cache(fixture.root);
    assets::model::ModelStore store(cache);
    assets::image::TextureStore images(cache);
    graphics::TextureLibrary textures(images);
    ModelSession session(store, images, NewModel{});
    const auto changes = CommandExecutor{}.execute(session, restored);
    REQUIRE(changes.size() == 8);
    REQUIRE(changes[2].selection);
    CHECK(changes[2].selection->ids.size() == 1);
    CHECK(store.count() == 0);

    ModelSession second;
    CommandExecutor{}.execute(second, sequence);
    CHECK(session.results().at("roof").selection->ids == second.results().at("roof").selection->ids);
    CHECK(session.compile() == second.compile());

    const auto& mesh = session.document().meshes.begin()->second;
    CHECK(mesh.faces.size() == 11);
    CHECK(mesh.vertices.size() == 14);
    CHECK(mesh.boundaryEdges().empty());
    const graphics::ModelBuilder builder(textures);
    const auto editable = session.preview(builder);
    const auto compiled = session.preview(builder, true);
    REQUIRE(editable->bounds);
    REQUIRE(compiled->bounds);
    CHECK(editable->bounds->maximum.y == 6);
    CHECK(compiled->bounds->maximum.y == 6);
    CHECK(store.count() == 0);

    const auto obj = fixture.root / "original.obj";
    graphics::ModelWriter{}.write(obj, session.document());
    const auto imported = graphics::ModelReader{}.read(obj);
    REQUIRE(imported.meshes.size() == 1);
    CHECK(imported.meshes.begin()->second.faces.size() == mesh.faces.size());
    CHECK(std::ranges::any_of(imported.materials, [](const auto& entry) {
        return entry.second.color.x == 0.5f && entry.second.color.y == 0.25f;
    }));

    const auto id = session.commit();
    const assets::model::ModelStore cold(cache);
    const auto native = cold.read(id);
    CHECK(*native == session.compile());
    REQUIRE(native->faces.size() == 24);
    auto library = graphics::ModelLibrary(cold, textures);
    const auto old = library.get(id);
    render::RenderScene scene;
    scene.camera.viewportWidth = 64;
    scene.camera.viewportHeight = 64;
    scene.camera.position = {0, 2, -20};
    scene.objects.push_back({.model = old});
    const auto frame = render::SoftwareRenderer{}.render(scene);
    CHECK(std::ranges::any_of(std::span(frame.color().data(), 64 * 64), [](auto pixel) { return pixel.red != 0; }));

    ModelSession edit(store, images, CachedModel{id});
    const auto node = "node." + std::to_string(edit.document().nodes.begin()->first);
    edit.execute({op::Translate{node, {2, 0, 0}}, {}});
    CHECK(edit.commit() == id);
    CHECK(store.count() == 1);
    CHECK(cold.read(id) == native);
    CHECK(library.get(id) == old);
    const auto reloaded = library.reload(id);
    REQUIRE(reloaded->bounds);
    CHECK(reloaded != old);
    CHECK(reloaded->bounds->minimum.x == old->bounds->minimum.x + 2);
    CHECK(scene.objects.front().model == old);
    const auto archive = archive::ArchiveReader{}.read(cache.open(cache::IndexId::Config), 5);
    CHECK(archive.get("unrelated.dat").payload == std::vector<std::uint8_t>{1, 2, 3});
}

TEST_CASE("Forge primitives produce consistently wound topology and reject invalid parameters", "[forge][model]") {
    constexpr std::array shapes{PrimitiveShape::Cube, PrimitiveShape::Plane, PrimitiveShape::Sphere,
                                PrimitiveShape::Cylinder, PrimitiveShape::Cone, PrimitiveShape::Torus};
    for (const auto shape : shapes) {
        CAPTURE(static_cast<int>(shape));
        ModelSession session;
        const auto result = session.execute({CreatePrimitive{.shape = shape, .segments = 8, .rings = 6}, "primitive"});
        const auto& mesh = session.document().meshes.at(*result.mesh);
        REQUIRE_FALSE(mesh.faces.empty());
        CHECK(mesh.connectedComponents().size() == 1);
        CHECK(mesh.boundaryEdges().size() == (shape == PrimitiveShape::Plane ? 4 : 0));
        for (const auto& [id, face] : mesh.faces) {
            CHECK(graphics::triangulateFace(mesh, face).size() == face.corners.size() - 2);
        }
        CHECK_THROWS_AS(session.execute({CreatePrimitive{.shape = shape, .segments = 2}, "bad"}), ForgeError);
        CHECK(session.document().meshes.size() == 1);
    }
}

TEST_CASE("Forge model edits stop at an invalid command and never reuse an undone ID", "[forge][model]") {
    ModelSession session;
    auto sequence = CommandReader{}.read(Building);
    sequence.commands.insert(sequence.commands.begin() + 2, ModelCommand{op::Extrude{"top", {0, 0, 0}}, "bad"});
    CHECK_THROWS_WITH(CommandExecutor{}.execute(session, sequence), Catch::Matchers::ContainsSubstring("Command 3"));
    const auto prior = session.results().at("base").mesh;
    CHECK(session.document().meshes.at(*prior).faces.size() == 6);
    CHECK_FALSE(session.results().contains("bad"));

    REQUIRE(session.undo()); // Selection.
    REQUIRE(session.undo()); // Primitive.
    REQUIRE(session.redo());
    CHECK(session.results().at("base").mesh == prior);
    REQUIRE(session.undo());
    const auto later = session.execute({CreatePrimitive{}, "later"});
    CHECK(*later.mesh > *prior);
    CHECK_THROWS_AS(CommandReader{}.read(R"({"format":"eldoria.forge","version":1,"target":{"type":"model.new"},"commands":[{"type":"model.unknown"}]})"), ForgeError);
}

TEST_CASE("Forge selections and transformations preserve shared geometry and validate stale references", "[forge][model]") {
    ModelSession session;
    const auto cube = session.execute({CreatePrimitive{}, "cube"});
    const auto original = session.compile();
    const auto bounds = session.execute({op::SelectByBounds{"cube", ModelElement::Face, {-1,1,-1}, {1,1,1}}, "top"});
    REQUIRE(bounds.selection->ids.size() == 1);
    const auto connected = session.execute({op::SelectConnected{"top"}, "all"});
    CHECK(connected.selection->ids.size() == 6);
    CHECK_THROWS_AS(session.execute({op::Mirror{"top", {1,0,0}, {}}, {} }), ForgeError);
    CHECK(session.compile() == original);
    session.execute({op::Rotate{"cube", {0,1,0}, {}, 1.57079632679f}, {}});
    session.execute({op::Align{"cube", 0, 4}, {}});
    session.execute({op::Mirror{"cube", {1,0,0}, {}}, {}});
    CHECK(session.compile().faces.size() == 12);
    const auto triangles = session.execute({op::Triangulate{"top"}, "triangles"});
    CHECK(triangles.selection->ids.size() == 2);
    const auto duplicated = session.execute({op::DuplicateMesh{"cube"}, "copy"});
    CHECK(duplicated.mesh != cube.mesh);
    session.execute({op::DeleteFaces{"triangles"}, {}});
    CHECK(session.document().meshes.at(*duplicated.mesh).faces.size() == 7);
    CHECK(session.document().meshes.at(*cube.mesh).faces.size() == 5);
    CHECK_THROWS_AS(session.execute({op::DeleteFaces{"triangles"}, {} }), ForgeError);
}

TEST_CASE("Forge bevel rejects excessive widths and Fill restores a selected boundary", "[forge][model]") {
    ModelSession session;
    const auto base = session.execute({CreatePrimitive{}, "base"});
    const auto before = session.compile();
    session.execute({op::SelectByBounds{"base", ModelElement::Vertex, {-1,-1,-1}, {-1,-1,-1}}, "corner"});
    CHECK_THROWS_AS(session.execute({op::Bevel{"corner", 2}, {} }), ForgeError);
    CHECK(session.compile() == before);
    session.execute({op::SelectByBounds{"base", ModelElement::Face, {-1,1,-1}, {1,1,1}}, "top"});
    session.execute({op::DeleteFaces{"top"}, {}});
    const auto boundary = session.document().meshes.at(*base.mesh).boundaryEdges();
    REQUIRE(boundary.size() == 4);
    session.execute({op::SelectElements{"base", ModelElement::Edge, {boundary.front()}}, "one"});
    CHECK_THROWS_AS(session.execute({op::Fill{"one"}, {} }), ForgeError);
    session.execute({op::SelectElements{"base", ModelElement::Edge, boundary}, "rim"});
    const auto fill = session.execute({op::Fill{"rim"}, "restored"});
    CHECK(fill.selection->ids.size() == 1);
    CHECK(session.document().meshes.at(*base.mesh).boundaryEdges().empty());
    CHECK(session.compile().faces.size() == before.faces.size());
}

TEST_CASE("Forge UV tools edit corners, and recoloring preserves shared materials", "[forge][model]") {
    ModelSession session;
    const auto base = session.execute({CreatePrimitive{}, "base"});
    session.execute({op::SelectByBounds{"base", ModelElement::Face, {-1,1,-1}, {1,1,1}}, "top"});
    session.execute({op::SelectConnected{"top"}, "all"});
    const auto shared = session.execute({op::CreateMaterial{{1,1,1}}, "shared"});
    session.execute({op::AssignMaterial{"all", "shared"}, {}});
    session.execute({op::Recolor{"top", {0.5f,0.5f,0.25f}}, {}});
    const auto face = session.results().at("top").selection->ids.front();
    const auto& mesh = [&]() -> const auto& { return session.document().meshes.at(*base.mesh); };
    CHECK(mesh().faces.at(face).material != shared.material);
    REQUIRE(std::ranges::count_if(mesh().faces, [&](const auto& entry) {
        return entry.second.material == shared.material;
    }) == 5);

    CHECK_THROWS_AS(session.execute({op::UnwrapUv{"all"}, {} }), ForgeError);
    CHECK_THROWS_AS(session.execute({op::RotateUv{"top", {}, 1}, {} }), ForgeError);
    const auto before = mesh().vertices.begin()->second.position;
    session.execute({op::UnwrapUv{"top"}, {}});
    session.execute({op::ProjectUv{"top", 1, 2}, {}});
    const auto uv = *mesh().faces.at(face).corners.front().uv;
    session.execute({op::TranslateUv{"top", {1,0}}, {}});
    CHECK(mesh().faces.at(face).corners.front().uv->x == uv.x + 1);
    session.execute({op::ScaleUv{"top", {2,2}, {}}, {}});
    session.execute({op::RotateUv{"top", {}, 0}, {}});
    CHECK(mesh().faces.at(face).corners.front().uv->x == (uv.x + 1) * 2);
    CHECK(mesh().vertices.begin()->second.position.x == before.x);
    session.execute({op::Retexture{"top", 5}, {}});
    REQUIRE(session.document().textures.size() == 1);
    CHECK_FALSE(session.validate().valid());
}

TEST_CASE("Forge merges node instances in document space and separates stable connected components", "[forge][model]") {
    ModelSession session;
    session.execute({CreatePrimitive{}, "base"});
    session.execute({CreatePrimitive{.position = {8,0,0}}, "second"});
    const auto original = session.compile();
    CHECK_THROWS_AS(session.execute({op::MergeMeshes{{"base", "base"}}, {} }), ForgeError);
    CHECK(session.compile() == original);
    const auto merged = session.execute({op::MergeMeshes{{"base", "second"}}, "merged"});
    REQUIRE(merged.mesh);
    const auto& mesh = session.document().meshes.at(*merged.mesh);
    CHECK(mesh.connectedComponents().size() == 2);
    CHECK(mesh.vertices.size() == 16);
    CHECK(session.compile() == original);

    session.execute({op::SelectByBounds{"merged", ModelElement::Face, {-1,1,-1}, {1,1,1}}, "top"});
    session.execute({op::RecalculateNormals{"top", true}, {}});
    const auto before = session.compile();
    session.execute({op::FlipNormals{"top"}, {}});
    CHECK(session.compile() != before);
    session.execute({op::FlipNormals{"top"}, {}});
    CHECK(session.compile() == before);

    const auto separated = session.execute({op::SeparateMesh{"merged"}, "parts"});
    REQUIRE(separated.createdMeshes.size() == 1);
    CHECK(session.document().meshes.at(*merged.mesh).vertices.size() == 8);
    CHECK(session.document().meshes.at(separated.createdMeshes.front()).vertices.size() == 8);
    CHECK(session.compile() == before);
    CHECK_THROWS_AS(session.execute({op::SeparateMesh{"merged"}, {} }), ForgeError);
}

TEST_CASE("Forge inset preserves the cap and edge subdivision preserves shared connectivity", "[forge][model]") {
    ModelSession session;
    const auto cube = session.execute({CreatePrimitive{.size = {8, 4, 8}}, "cube"});
    const auto top = session.execute({op::SelectByBounds{"cube", ModelElement::Face, {-4,2,-4}, {4,2,4}}, "top"});
    const auto prior = session.compile();
    CHECK_THROWS_AS(session.execute({op::Inset{"top", 4}, {} }), ForgeError);
    CHECK(session.compile() == prior);
    const auto inset = session.execute({op::Inset{"top", 1}, "inset"});
    REQUIRE(inset.selection->ids == top.selection->ids);
    const auto& mesh = [&]() -> const auto& { return session.document().meshes.at(*cube.mesh); };
    REQUIRE(mesh().faces.size() == 10);
    const auto edge = mesh().faces.at(inset.selection->ids.front()).corners.front().edge;
    const auto adjacent = mesh().facesUsing(edge);
    REQUIRE(adjacent.size() == 2);
    session.execute({op::SelectElements{"cube", ModelElement::Edge, {edge}}, "edge"});
    const auto split = session.execute({op::Subdivide{"edge"}, "mid"});
    REQUIRE(split.selection->ids.size() == 1);
    CHECK(mesh().facesAt(split.selection->ids.front()) == adjacent);
    CHECK(mesh().boundaryEdges().empty());
    CHECK(session.validate().valid());
    CHECK_THROWS_AS(session.execute({op::Subdivide{"edge"}, {} }), ForgeError);
}

TEST_CASE("Forge deformations preserve topology and reject invalid positions atomically", "[forge][model]") {
    ModelSession session;
    const auto base = session.execute({CreatePrimitive{}, "base"});
    session.execute({op::SelectByBounds{"base", ModelElement::Face, {-1,-1,-1}, {1,1,1}}, "faces"});
    session.execute({op::Triangulate{"faces"}, "triangles"});
    const auto initial = session.compile();
    const auto& mesh = [&]() -> const auto& { return session.document().meshes.at(*base.mesh); };
    const auto stable = mesh().vertices.begin()->first;
    const auto position = mesh().vertices.at(stable).position;
    const auto edgeCount = mesh().edges.size();
    CHECK_THROWS_AS(session.execute({op::Bend{"triangles", 0, {}, 2}, {} }), ForgeError);
    CHECK_THROWS_AS(session.execute({op::Twist{"triangles", 3, {}, 0.1f}, {} }), ForgeError);
    CHECK_THROWS_AS(session.execute({op::Taper{"triangles", 0, {}, 1}, {} }), ForgeError);
    CHECK_THROWS_AS(session.execute({op::Inflate{"triangles", std::numeric_limits<float>::infinity()}, {} }), ForgeError);
    CHECK_THROWS_AS(session.execute({op::Smooth{"triangles", 0.3f, 0}, {} }), ForgeError);
    CHECK(session.compile() == initial);

    for (ModelAction action : std::vector<ModelAction>{
        op::Bend{"triangles", 0, {}, 0.1f}, op::Twist{"triangles", 1, {}, 0.1f},
        op::Taper{"triangles", 1, {}, 0.2f}, op::Inflate{"triangles", 0.1f}, op::Smooth{"triangles", 0.2f, 2}
    }) {
        session.execute({std::move(action), {}});
        CHECK(mesh().edges.size() == edgeCount);
        CHECK(mesh().faces.size() == 12);
        CHECK((mesh().vertices.at(stable).position - position).length() > 0.001f);
        REQUIRE(session.undo());
    }
    CHECK(session.compile() == initial);
}

TEST_CASE("Forge bridges congruent loops and cuts a manifold quad strip", "[forge][model]") {
    ModelSession session;
    session.execute({CreatePrimitive{.shape = PrimitiveShape::Plane, .size = {4,2,4}}, "top"});
    session.execute({CreatePrimitive{.shape = PrimitiveShape::Plane, .size = {4,2,4}, .position = {0,4,0}}, "bottom"});
    session.execute({op::Mirror{"bottom", {0,1,0}, {}}, {}});
    const auto merged = session.execute({op::MergeMeshes{{"top", "bottom"}}, "both"});
    session.execute({op::SelectByBounds{"both", ModelElement::Edge, {-2,0,-2}, {2,0,2}}, "upper"});
    session.execute({op::SelectByBounds{"both", ModelElement::Edge, {-2,-4,-2}, {2,-4,2}}, "lower"});
    CHECK_THROWS_AS(session.execute({op::Bridge{"upper", "lower", 4}, {} }), ForgeError);
    const auto bridge = session.execute({op::Bridge{"upper", "lower", 0}, "joined"});
    CHECK(bridge.selection->ids.size() == 4);
    const auto& closed = session.document().meshes.at(*merged.mesh);
    CHECK(closed.boundaryEdges().empty());
    CHECK(closed.connectedComponents().size() == 1);
    session.execute({op::SelectElements{"both", ModelElement::Edge, {closed.edges.begin()->first}}, "inside"});
    CHECK_THROWS_AS(session.execute({op::LoopCut{"inside"}, {} }), ForgeError);

    ModelSession strip;
    const auto plane = strip.execute({CreatePrimitive{.shape = PrimitiveShape::Plane}, "quad"});
    const auto start = strip.document().meshes.at(*plane.mesh).edges.begin()->first;
    strip.execute({op::SelectElements{"quad", ModelElement::Edge, {start}}, "start"});
    const auto cut = strip.execute({op::LoopCut{"start"}, "cut"});
    REQUIRE(cut.selection->ids.size() == 1);
    const auto& result = strip.document().meshes.at(*plane.mesh);
    CHECK(result.faces.size() == 2);
    CHECK(result.vertices.size() == 6);
    CHECK(result.facesUsing(cut.selection->ids.front()).size() == 2);
    CHECK(strip.validate().valid());
}

TEST_CASE("Forge dissolves a planar interior edge and splits selected faces without moving positions", "[forge][model]") {
    ModelSession session;
    const auto plane = session.execute({CreatePrimitive{.shape = PrimitiveShape::Plane}, "plane"});
    session.execute({op::SelectByBounds{"plane", ModelElement::Face, {-1,0,-1}, {1,0,1}}, "face"});
    const auto triangles = session.execute({op::Triangulate{"face"}, "triangles"});
    const auto mesh = [&]() -> const auto& { return session.document().meshes.at(*plane.mesh); };
    for (const auto& [id, edge] : mesh().edges) {
        if (mesh().facesUsing(id).size() == 2) {
            session.execute({op::SelectElements{"plane", ModelElement::Edge, {id}}, "diagonal"});
            break;
        }
    }
    session.execute({op::Dissolve{"diagonal"}, "quad"});
    CHECK(mesh().faces.size() == 1);
    CHECK(mesh().faces.begin()->second.corners.size() == 4);
    CHECK_THROWS_AS(session.execute({op::Dissolve{"diagonal"}, {} }), ForgeError);
    REQUIRE(session.undo());
    session.execute({op::SelectElements{"plane", ModelElement::Face, {triangles.selection->ids.front()}}, "half"});
    session.execute({op::Split{"half"}, {}});
    CHECK(mesh().vertices.size() == 6);
    CHECK(mesh().connectedComponents().size() == 2);
    CHECK_THROWS_AS(session.execute({op::Split{"half"}, {} }), ForgeError);
}

TEST_CASE("Forge decimation removes a planar fan center while preserving its boundary surface", "[forge][model]") {
    const Copy copy;
    const auto obj = copy.root / "fan.obj";
    {
        std::ofstream out(obj);
        out << "v 0 0 0\nv 4 0 0\nv 4 4 0\nv 0 4 0\nv 2 2 0\n"
               "f 1 2 5\nf 2 3 5\nf 3 4 5\nf 4 1 5\n";
    }
    ModelSession session(ImportedModel{obj});
    const auto id = session.document().meshes.begin()->first;
    const auto mesh = "mesh." + std::to_string(id);
    const auto initial = session.compile();
    session.execute({op::SelectByBounds{mesh, ModelElement::Vertex, {0,0,0}, {0,0,0}}, "rim"});
    CHECK_THROWS_AS(session.execute({op::Decimate{"rim"}, {} }), ForgeError);
    CHECK(session.compile() == initial);
    session.execute({op::SelectByBounds{mesh, ModelElement::Vertex, {2,2,0}, {2,2,0}}, "center"});
    session.execute({op::Decimate{"center"}, {}});
    const auto simplified = session.compile();
    CHECK(simplified.vertices.size() == 4);
    CHECK(simplified.faces.size() == 2);
    CHECK(session.document().meshes.at(id).boundaryEdges().size() == 4);
}

TEST_CASE("Forge collapse and weld preserve stable surviving vertex IDs", "[forge][model]") {
    ModelSession session;
    const auto plane = session.execute({CreatePrimitive{.shape = PrimitiveShape::Plane, .size = {4,2,4}}, "plane"});
    session.execute({op::SelectByBounds{"plane", ModelElement::Edge, {-2,0,-2}, {-2,0,2}}, "side"});
    const auto edge = session.results().at("side").selection->ids.front();
    const auto& geometry = session.document().meshes.at(*plane.mesh);
    const auto existing = geometry.edges.at(edge).a;
    const auto collapsed = session.execute({op::Collapse{"side"}, "collapse"});
    REQUIRE(collapsed.selection->ids == std::vector{existing});
    CHECK(session.document().meshes.at(*plane.mesh).vertices.size() == 3);
    CHECK(session.compile().faces.size() == 1);
    CHECK_THROWS_AS(session.execute({op::Collapse{"side"}, {} }), ForgeError);

    ModelSession weld;
    const auto shape = weld.execute({CreatePrimitive{.shape = PrimitiveShape::Plane}, "shape"});
    weld.execute({op::SelectByBounds{"shape", ModelElement::Face, {-1,0,-1}, {1,0,1}}, "quad"});
    const auto tris = weld.execute({op::Triangulate{"quad"}, "triangles"});
    weld.execute({op::SelectElements{"shape", ModelElement::Face, {tris.selection->ids.front()}}, "half"});
    weld.execute({op::Split{"half"}, {}});
    weld.execute({op::SelectByBounds{"shape", ModelElement::Vertex, {-1,0,-1}, {1,0,1}}, "all"});
    CHECK_THROWS_AS(weld.execute({op::Weld{"all", -1}, {} }), ForgeError);
    weld.execute({op::Weld{"all", 0}, {}});
    CHECK(weld.document().meshes.at(*shape.mesh).vertices.size() == 4);
    CHECK(weld.document().meshes.at(*shape.mesh).faces.size() == 2);
}

TEST_CASE("Forge box Booleans compute solid volumes and reject nonmanifold contact", "[forge][model]") {
    const auto measure = [](const graphics::model_document::Mesh& mesh) {
        double volume = 0;
        for (const auto& [id, face] : mesh.faces) {
            for (const auto triangle : graphics::triangulateFace(mesh, face)) {
                const auto& a = mesh.vertices.at(face.corners[triangle[0]].vertex).position;
                const auto& b = mesh.vertices.at(face.corners[triangle[1]].vertex).position;
                const auto& c = mesh.vertices.at(face.corners[triangle[2]].vertex).position;
                volume += a.dot(b.cross(c)) / 6.0;
            }
        }
        return volume;
    };
    for (const auto [operation, volume] : std::array{
        std::pair{op::SolidOperation::Union, 96.0}, std::pair{op::SolidOperation::Difference, 32.0},
        std::pair{op::SolidOperation::Intersection, 32.0}
    }) {
        ModelSession session;
        session.execute({CreatePrimitive{.size = {4,4,4}}, "first"});
        session.execute({CreatePrimitive{.size = {4,4,4}, .position = {2,0,0}}, "second"});
        session.execute({op::SelectByBounds{"first", ModelElement::Face, {-2,-2,-2}, {2,2,2}}, "all"});
        const auto material = session.execute({op::CreateMaterial{{0.5f,0.25f,0.125f}}, "wood"});
        session.execute({op::AssignMaterial{"all", "wood"}, {}});
        const auto output = session.execute({op::BooleanSolid{"first", "second", operation}, "solid"});
        REQUIRE(output.mesh);
        const auto& mesh = session.document().meshes.at(*output.mesh);
        CHECK(mesh.boundaryEdges().empty());
        CHECK(std::abs(measure(mesh) - volume) < 0.001);
        CHECK(session.validate().valid());
        CHECK(std::ranges::any_of(mesh.faces, [&](const auto& entry) { return entry.second.material == material.material; }));
    }
    ModelSession contact;
    contact.execute({CreatePrimitive{.size = {4,4,4}}, "first"});
    contact.execute({CreatePrimitive{.size = {4,4,4}, .position = {4,4,0}}, "second"});
    const auto before = contact.compile();
    CHECK_THROWS_AS(contact.execute({op::BooleanSolid{"first", "second", op::SolidOperation::Union}, {} }), ForgeError);
    CHECK(contact.compile() == before);
    contact.execute({CreatePrimitive{.shape = PrimitiveShape::Plane}, "plane"});
    CHECK_THROWS_AS(contact.execute({op::BooleanSolid{"first", "plane", op::SolidOperation::Difference}, {} }), ForgeError);
}
