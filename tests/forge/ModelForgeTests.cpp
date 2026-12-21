#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <limits>

#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "archive/ArchiveHashes.h"
#include "animation/FrameStore.h"
#include "archive/ArchiveReader.h"
#include "archive/ArchiveWriter.h"
#include "binary/ByteReader.h"
#include "command/CommandExecutor.h"
#include "command/CommandReader.h"
#include "command/CommandWriter.h"
#include "graphics/model/ModelLibrary.h"
#include "graphics/appearance/ComponentFit.h"
#include "graphics/model/ModelDocumentBuilder.h"
#include "forge/model/ModelOperations.h"
#include "assets/model/ModelEncoder.h"
#include "assets/model/ModelDecoder.h"
#include "model/ModelSession.h"
#include "assets/model/ModelStore.h"
#include "live/LiveWorkspace.h"
#include "live/DocumentLifecycle.h"
#include "render/backend/software/SoftwareRenderer.h"
#include "render/scene/Pose.h"

namespace {
using namespace eld::forge;
using namespace eld::graphics::model;
namespace native = eld::assets::model;
using eld::math::Vec3;
using Bytes = std::vector<std::uint8_t>;

struct CacheFixture {
    CacheFixture() {
        auto pattern = (std::filesystem::temp_directory_path() / "eldoria-model-forge-XXXXXX").string();
        REQUIRE(::mkdtemp(pattern.data()));
        root = pattern;
        REQUIRE(std::ofstream(root / ".asset-pipeline-copy"));
        REQUIRE(std::ofstream(root / "main_file_cache.dat", std::ios::binary));
        for (int id = 0; id < 5; ++id) {
            REQUIRE(std::ofstream(root / ("main_file_cache.idx" + std::to_string(id)), std::ios::binary));
        }
        const eld::cache::Cache cache(root);
        auto config = cache.open(eld::cache::IndexId::Config);
        using eld::archive::ArchiveWriter;
        using eld::archive::hashName;
        constexpr auto None = eld::binary::CompressionType::None;
        for (std::uint16_t id = 0; id < 5; ++id) {
            REQUIRE(config.create({{0}, None}) == id);
        }
        const ArchiveWriter metadata(std::vector<eld::archive::ArchiveMember>{
            {hashName("model_version"), {}}, {hashName("model_crc"), {}},
            {hashName("model_index"), {}}, {hashName("unrelated.dat"), {1, 2, 3}}
        });
        REQUIRE(config.create({metadata.serialize(), None}) == 5);
        const ArchiveWriter textures{
            {{hashName("index.dat"), {0, 1, 0, 1, 2, 255, 255, 255, 0, 0, 0, 1, 0, 1, 0}},
             {hashName("0.dat"), {0, 0, 1}}}
        };
        REQUIRE(config.create({textures.serialize(), None}) == 6);
    }

    ~CacheFixture() {
        std::error_code ignored;
        std::filesystem::remove_all(root, ignored);
    }

    std::vector<Bytes> snapshot() const {
        std::vector<Bytes> bytes;
        for (const auto& entry : std::filesystem::directory_iterator(root)) {
            if (entry.path().filename().string().starts_with("main_file_cache.")) {
                std::ifstream input(entry.path(), std::ios::binary);
                REQUIRE(input);
                bytes.emplace_back(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
            }
        }
        std::ranges::sort(bytes);
        REQUIRE(bytes.size() == 6);
        return bytes;
    }

    std::filesystem::path root;
};

constexpr auto Watchpost = R"({
  "format": "eldoria.forge",
  "version": 1,
  "target": {"type":"new_model"},
  "commands": [
    {"type":"primitive","kind":"cube","name":"Watchpost","size":[16,16,16]},
    {"type":"select_geometry","save_as":"cap","mesh":"Watchpost","element":"face",
     "query":{"type":"bounds","min":[-8,16,-8],"max":[8,16,8]}},
    {"type":"extrude","selection":"cap","offset":[0,8,0]},
    {"type":"translate","selection":"cap","offset":[2,0,0]},
    {"type":"create_material","name":"Copper","color":[0.84,0.49,0.23]},
    {"type":"assign_material","selection":"cap","material":"Copper"}
  ]
})";

std::size_t coloredPixels(const std::shared_ptr<const eld::render::RenderModel>& model) {
    eld::render::RenderScene scene;
    scene.camera = {.position = {0, 10, -50}, .viewportWidth = 128, .viewportHeight = 128};
    scene.objects.push_back({.model = model});
    const auto frame = eld::render::SoftwareRenderer{}.render(scene);
    return std::ranges::count_if(std::span(frame.color().data(), 128 * 128), [](auto pixel) {
        return pixel.red || pixel.green || pixel.blue;
    });
}

}

TEST_CASE("Forge replays, previews, cold reads and replaces an original model on an isolated cache", "[forge][model-forge]") {
    const CacheFixture fixture;
    const eld::cache::Cache cache(fixture.root);
    const auto unchanged = fixture.snapshot();
    const auto sequence = CommandReader{}.read(Watchpost);
    const auto canonical = CommandWriter{}.write(sequence);
    CHECK(CommandWriter{}.write(CommandReader{}.read(canonical)) == canonical);

    ModelSession session(cache, NewModel{});
    CHECK(session.draft().document.meshes.empty());
    CommandExecutor{}.execute(session, sequence);
    REQUIRE(session.draft().document.meshes.size() == 1);
    CHECK(session.draft().document.meshes.front().faces.size() == 10);
    CHECK(session.draft().selections.at("cap").ids.size() == 1);
    CHECK(session.undo());
    CHECK(session.draft().document.meshes.empty());
    CHECK(session.redo());
    CHECK_FALSE(session.validate().valid());
    const eld::graphics::ModelCompileOptions compile{.quantizeColor = true};
    CHECK(session.validate(compile).valid());
    CHECK(coloredPixels(session.preview(ModelPreviewKind::Editable)) > 100);
    CHECK(coloredPixels(session.preview(ModelPreviewKind::Compiled, compile)) > 100);
    CHECK(fixture.snapshot() == unchanged);

    const auto committed = session.commit(compile);
    REQUIRE(committed.created);
    CHECK(committed.storeRefreshed);
    const native::ModelStore cold(eld::cache::Cache(fixture.root));
    const auto readback = cold.read(committed.id);
    CHECK(readback->faces.size() == 20);
    const eld::assets::image::TextureStore images(cache);
    eld::graphics::TextureLibrary textures(images);
    eld::graphics::ModelLibrary library(cold, textures);
    eld::render::RenderObject retained{library.get(committed.id), {}};
    CHECK(coloredPixels(retained.model) > 100);

    ModelSession second(cache, StoredModel{committed.id});
    ModelSession stale(cache, StoredModel{committed.id});
    const auto initial = second.draft().document.meshes.front().vertices.front().position;
    const auto mesh = second.draft().document.meshes.front().id;
    second.execute(SelectGeometry{"all", mesh, ElementKind::Vertex, AllGeometry{}});
    second.execute(TransformGeometry{"all", TranslateGeometry{{4, 0, 0}}});
    second.rollback();
    CHECK(second.draft().document.meshes.front().vertices.front().position.x == initial.x);
    second.execute(SelectGeometry{"all", mesh, ElementKind::Vertex, AllGeometry{}});
    second.execute(TransformGeometry{"all", TranslateGeometry{{4, 0, 0}}});
    CHECK(second.commit().id == committed.id);
    const auto after = fixture.snapshot();
    CHECK_THROWS_AS(stale.commit(), ForgeError);
    CHECK(fixture.snapshot() == after);
    const auto replacement = library.reload(committed.id);
    REQUIRE(replacement != retained.model);
    CHECK(library.get(committed.id) == replacement);
    CHECK(replacement->bounds->minimum.x == retained.model->bounds->minimum.x + 4);
}

TEST_CASE("Forge model commands reject an invalid sequence without changing draft or history", "[forge][model-forge]") {
    const CacheFixture fixture;
    const eld::cache::Cache cache(fixture.root);
    const auto unchanged = fixture.snapshot();
    const auto source = CommandReader{}.read(Watchpost);
    ModelSession session(cache, NewModel{});
    auto mixed = source;
    mixed.commands.emplace_back(ModelCommand{TransformGeometry{"missing", TranslateGeometry{{2, 0, 0}}}});
    CHECK_THROWS_AS(CommandExecutor{}.execute(session, mixed), ForgeError);
    CHECK(session.draft().document.nodes.empty());
    CHECK_FALSE(session.undo());
    CHECK(fixture.snapshot() == unchanged);
    CHECK_THROWS_AS(CommandReader{}.read(R"({"format":"eldoria.forge","version":1,"target":{"type":"new_model"},"commands":[{"type":"align","selection":"a","axis":8,"position":0}]})"), ForgeError);
    CHECK_THROWS_AS(CommandReader{}.read(R"({"format":"eldoria.forge","version":1,"target":{"type":"new_model"},"commands":[{"type":"fill","selection":"a"}]})"), ForgeError);
}

TEST_CASE("Forge creates each editable primitive with deterministic ordered topology", "[forge][model-forge]") {
    const CacheFixture fixture;
    const auto kind = GENERATE(PrimitiveKind::Cube, PrimitiveKind::Plane, PrimitiveKind::Sphere,
                               PrimitiveKind::Cylinder, PrimitiveKind::Cone, PrimitiveKind::Torus);
    const eld::cache::Cache cache(fixture.root);
    ModelSession first(cache, NewModel{}), replay(cache, NewModel{});
    const ModelTarget target = NewModel{};
    const CommandSequence sequence{target, {ModelCommand{AddPrimitive{kind, "Shape"}}}};
    const auto canonical = CommandWriter{}.write(sequence);
    first.execute(sequence);
    replay.execute(CommandReader{}.read(canonical));
    const auto& actual = first.draft().document.meshes.at(0);
    REQUIRE_FALSE(actual.faces.empty());
    CHECK(actual.faces.size() == replay.draft().document.meshes.at(0).faces.size());
    CHECK(actual.vertices.back().id == replay.draft().document.meshes.at(0).vertices.back().id);
}

TEST_CASE("Forge geometry operations preserve stable addressing and derive new edges and corners", "[forge][model-forge]") {
    const CacheFixture fixture;
    const eld::cache::Cache cache(fixture.root);
    ModelSession session(cache, NewModel{});
    const NamedGeometry mesh{"Plane"};
    session.execute(AddPrimitive{PrimitiveKind::Plane, "Plane"});
    session.execute(SelectGeometry{"face", mesh, ElementKind::Face, AllGeometry{}});
    const auto face = session.draft().selections.at("face").ids.front();
    const auto root = session.draft().document.nodes.at(0).id;

    SECTION("inset, subdivide, triangulate and delete") {
        session.execute(InsetFaces{"face", 0.25f});
        CHECK(session.draft().document.meshes.at(0).faces.size() == 5);
        session.execute(SubdivideFaces{"face"});
        CHECK(session.draft().document.meshes.at(0).faces.size() == 8);
        session.execute(SelectGeometry{"all", mesh, ElementKind::Face, AllGeometry{}});
        session.execute(TriangulateFaces{"all"});
        CHECK(session.draft().document.meshes.at(0).faces.size() == 12);
        CHECK(session.draft().document.meshes.at(0).faces.front().id == face);
        session.execute(DeleteFaces{"face"});
        CHECK(session.draft().document.meshes.at(0).faces.size() == 11);
        CHECK(session.draft().selections.at("face").ids.empty());
    }
    SECTION("material, normals and UV editing") {
        session.execute(CreateModelMaterial{"Stone", {1, 1, 1}});
        session.execute(AssignModelMaterial{"face", std::string("Stone")});
        session.execute(SelectGeometry{"white", mesh, ElementKind::Face, GeometryMaterial{std::string("Stone")}});
        CHECK(session.draft().selections.at("white").ids == std::vector<GeometryId>{face});
        session.execute(ProjectFaceUvs{"face", 1, 16});
        session.execute(TransformFaceUvs{"face", {1, 0}, {1, 1}, 0});
        session.execute(RetextureFaces{"face", 0});
        CHECK(session.validate().valid());
        session.execute(RecalculateFaceNormals{"face"});
        const auto normal = session.draft().document.meshes.at(0).faces.at(0).corners[0].normal;
        REQUIRE(normal);
        session.execute(FlipFaceNormals{"face"});
        CHECK(session.draft().document.meshes.at(0).faces.at(0).corners[0].normal->y == -normal->y);
        session.execute(RecolorFaces{"face", {.4f, .7f, .3f}});
        CHECK_FALSE(session.validate().valid());
    }
    SECTION("connected, explicit and bounds selections with object and mesh transformations") {
        const auto vertex = session.draft().document.meshes.at(0).vertices.at(0).id;
        const auto edge = session.draft().document.meshes.at(0).edges.at(0).id;
        session.execute(SelectGeometry{"linked", mesh, ElementKind::Edge, ConnectedGeometry{edge}});
        CHECK(session.draft().selections.at("linked").ids.size() == 4);
        session.execute(SelectGeometry{"one", mesh, ElementKind::Vertex, GeometryIds{{vertex}}});
        CHECK_THROWS_AS(session.execute(TransformGeometry{"one", MirrorGeometry{0}}), ForgeError);
        session.execute(SetNodeTransform{root, {3, 0, 0}, {0, 90, 0}, {1, 1, 1}});
        CHECK(session.draft().document.nodes.front().transform.position.x == 3);
        session.execute(TransformGeometry{"linked", MirrorGeometry{0}});
        session.execute(TransformGeometry{"linked", RotateGeometry{{0, 90, 0}}});
        session.execute(TransformGeometry{"linked", ScaleGeometry{{2, 1, 2}}});
        session.execute(TransformGeometry{"linked", AlignGeometry{1, 3}});
        session.execute(DuplicateModelMesh{mesh, "Independent"});
        CHECK(session.draft().document.meshes.at(1).vertices.at(0).id != vertex);
        CHECK(session.draft().document.meshes.at(0).vertices.at(0).position.y == 3);
    }
}

TEST_CASE("Forge supports ordered bridge and fill plus bounded deterministic deformation", "[forge][model-forge]") {
    const CacheFixture fixture;
    const eld::cache::Cache cache(fixture.root);
    ModelSession session(cache, NewModel{});
    const NamedGeometry mesh{"Bridge"};
    session.execute(AddPrimitive{PrimitiveKind::Cube, "Bridge"});
    session.execute(SelectGeometry{"existing", mesh, ElementKind::Face, AllGeometry{}});
    session.execute(DeleteFaces{"existing"});
    const auto& vertices = session.draft().document.meshes.at(0).vertices;
    const std::vector<GeometryId> bottom{vertices[0].id, vertices[1].id, vertices[2].id, vertices[3].id};
    const std::vector<GeometryId> top{vertices[4].id, vertices[5].id, vertices[6].id, vertices[7].id};
    session.execute(BridgeLoops{mesh, bottom, top});
    session.execute(FillFace{mesh, std::vector<GeometryId>(top.rbegin(), top.rend())});
    CHECK(session.draft().document.meshes.at(0).faces.size() == 5);
    session.execute(SelectGeometry{"whole", mesh, ElementKind::Vertex, AllGeometry{}});
    const auto kind = GENERATE(DeformKind::Bend, DeformKind::Twist, DeformKind::Taper, DeformKind::Inflate, DeformKind::Smooth);
    const auto amount = kind == DeformKind::Smooth || kind == DeformKind::Inflate ? 0.2f : 0.01f;
    session.execute(DeformGeometry{"whole", kind, amount, 1});
    CHECK(session.draft().document.meshes.at(0).faces.size() == 5);
    CHECK(session.undo());
    CHECK(session.redo());
}

TEST_CASE("Forge splits, dissolves, welds and bevels ordered topology with stable surviving IDs", "[forge][model-forge]") {
    const CacheFixture fixture;
    const eld::cache::Cache cache(fixture.root);
    ModelSession session(cache, NewModel{});
    const NamedGeometry mesh{"Edit"};
    session.execute(AddPrimitive{PrimitiveKind::Plane, "Edit"});
    session.execute(SelectGeometry{"all", mesh, ElementKind::Face, AllGeometry{}});
    SECTION("split and collapse a boundary edge") {
        const auto edge = session.draft().document.meshes.front().edges.front();
        session.execute(SelectGeometry{"edge", mesh, ElementKind::Edge, GeometryIds{{edge.id}}});
        session.execute(SplitEdges{"edge", 0.5f});
        CHECK(session.draft().document.meshes.front().vertices.size() == 5);
        CHECK(session.draft().document.meshes.front().faces.front().corners.size() == 5);
        session.execute(CollapseEdge{"edge", edge.a});
        CHECK(session.draft().document.meshes.front().vertices.size() == 4);
        CHECK(session.draft().document.meshes.front().faces.front().corners.size() == 4);
    }
    SECTION("dissolve a triangulation diagonal") {
        session.execute(TriangulateFaces{"all"});
        REQUIRE(session.draft().document.meshes.front().faces.size() == 2);
        const auto diagonal = session.draft().document.meshes.front().edges.back().id;
        const auto surviving = session.draft().document.meshes.front().faces.front().id;
        session.execute(SelectGeometry{"diagonal", mesh, ElementKind::Edge, GeometryIds{{diagonal}}});
        session.execute(DissolveEdge{"diagonal"});
        REQUIRE(session.draft().document.meshes.front().faces.size() == 1);
        CHECK(session.draft().document.meshes.front().faces.front().id == surviving);
        CHECK(session.draft().document.meshes.front().faces.front().corners.size() == 4);
    }
    SECTION("weld rejects accidental face deletion") {
        session.execute(TriangulateFaces{"all"});
        const auto edge = session.draft().document.meshes.front().edges.front();
        session.execute(SelectGeometry{"vertices", mesh, ElementKind::Vertex, GeometryIds{{edge.a, edge.b}}});
        CHECK_THROWS_AS(session.execute(WeldVertices{"vertices", edge.a, 32}), ForgeError);
        CHECK(session.draft().document.meshes.front().vertices.size() == 4);
    }
    SECTION("bevel retains the inner face and outer border") {
        const auto cap = session.draft().document.meshes.front().faces.front().id;
        session.execute(BevelFaces{"all", 0.25f, 2});
        REQUIRE(session.draft().document.meshes.front().faces.size() == 5);
        CHECK(session.draft().document.meshes.front().faces.front().id == cap);
        CHECK(session.draft().document.meshes.front().vertices.front().position.y == -2);
    }
}

TEST_CASE("Forge replays convex Boolean union, difference and intersection as closed editable meshes",
          "[forge][model-forge]") {
    const CacheFixture fixture;
    const eld::cache::Cache cache(fixture.root);
    ModelSession session(cache, NewModel{});
    session.execute(AddPrimitive{PrimitiveKind::Cube, "Left", {8, 8, 8}});
    session.execute(AddPrimitive{PrimitiveKind::Cube, "Right", {8, 8, 8}});
    session.execute(SetNodeTransform{session.draft().document.nodes.back().id, {4, 0, 0}, {}, {1, 1, 1}});
    const auto kind = GENERATE(BooleanKind::Union, BooleanKind::Difference, BooleanKind::Intersection);
    const ModelTarget target = NewModel{};
    const CommandSequence sequence{target, {ModelCommand{BooleanModel{kind, std::string("Left"),
        std::string("Right"), "Result"}}}};
    const auto recipe = CommandWriter{}.write(sequence);
    CHECK(CommandWriter{}.write(CommandReader{}.read(recipe)) == recipe);
    session.execute(CommandReader{}.read(recipe));
    REQUIRE(session.draft().document.meshes.size() == 1);
    const auto& mesh = session.draft().document.meshes.front();
    REQUIRE_FALSE(mesh.faces.empty());
    CHECK(session.validate().valid());
    const auto model = session.preview(ModelPreviewKind::Compiled);
    REQUIRE(model->bounds);
    if (kind == BooleanKind::Union) {
        CHECK(model->bounds->minimum.x == -4);
        CHECK(model->bounds->maximum.x == 8);
    } else if (kind == BooleanKind::Difference) {
        CHECK(model->bounds->minimum.x == -4);
        CHECK(model->bounds->maximum.x == 0);
    } else {
        CHECK(model->bounds->minimum.x == 0);
        CHECK(model->bounds->maximum.x == 4);
    }
}

TEST_CASE("Forge cuts quad loops, separates and rejoins meshes, and unwraps face islands", "[forge][model-forge]") {
    const CacheFixture fixture;
    const eld::cache::Cache cache(fixture.root);
    ModelSession session(cache, NewModel{});
    const NamedGeometry mesh{"Body"};
    session.execute(AddPrimitive{PrimitiveKind::Cube, "Body"});
    const auto& initial = session.draft().document.meshes.front();
    const auto seed = initial.edges.front().id;
    const auto upper = initial.faces.back().id;

    SECTION("loop cut") {
        session.execute(SelectGeometry{"ring", mesh, ElementKind::Edge, GeometryIds{{seed}}});
        session.execute(LoopCut{"ring"});
        const auto& cut = session.draft().document.meshes.front();
        CHECK(cut.faces.size() == 10);
        CHECK(cut.vertices.size() == 12);
        CHECK(std::ranges::all_of(cut.faces, [](const auto& face) { return face.corners.size() == 4; }));
        CHECK(session.validate().valid());
    }
    SECTION("separate and merge") {
        session.execute(SelectGeometry{"cap", mesh, ElementKind::Face, GeometryIds{{upper}}});
        session.execute(SeparateModelFaces{"cap", "Lid"});
        REQUIRE(session.draft().document.meshes.size() == 2);
        CHECK(session.draft().document.meshes[0].faces.size() == 5);
        CHECK(session.draft().document.meshes[1].faces.front().id == upper);
        session.execute(MergeModelMeshes{mesh, std::string("Lid")});
        REQUIRE(session.draft().document.meshes.size() == 1);
        CHECK(session.draft().document.meshes.front().faces.size() == 6);
        CHECK(session.draft().selections.at("cap").mesh == session.draft().document.meshes.front().id);
    }
    SECTION("unwrap") {
        session.execute(SelectGeometry{"all", mesh, ElementKind::Face, AllGeometry{}});
        session.execute(UnwrapFaceUvs{"all", 0.07f});
        const auto& result = session.draft().document.meshes.front();
        CHECK(result.faces[0].corners[0].uv->x != result.faces[1].corners[0].uv->x);
        for (const auto& face : result.faces) {
            for (const auto& corner : face.corners) {
                REQUIRE(corner.uv);
                CHECK(corner.uv->x >= 0);
                CHECK(corner.uv->y <= 1);
            }
        }
    }
    SECTION("decimate") {
        session.execute(SelectGeometry{"all", mesh, ElementKind::Face, AllGeometry{}});
        session.execute(TriangulateFaces{"all"});
        REQUIRE(session.draft().document.meshes.front().faces.size() == 12);
        session.execute(DecimateMesh{mesh, 10});
        CHECK(session.draft().document.meshes.front().faces.size() == 10);
        CHECK(session.validate().valid());
    }
}

TEST_CASE("Forge Boolean handles touching solids and rejects open operands without changing the draft",
          "[forge][model-forge]") {
    const CacheFixture fixture;
    const eld::cache::Cache cache(fixture.root);
    ModelSession session(cache, NewModel{});
    session.execute(AddPrimitive{PrimitiveKind::Cube, "First", {8, 8, 8}});
    SECTION("Touching solids") {
        session.execute(AddPrimitive{PrimitiveKind::Cube, "Second", {8, 8, 8}});
        session.execute(SetNodeTransform{session.draft().document.nodes.back().id, {8, 0, 0}, {}, {1, 1, 1}});
        const auto kind = GENERATE(BooleanKind::Union, BooleanKind::Difference, BooleanKind::Intersection);
        session.execute(BooleanModel{kind, std::string("First"), std::string("Second"), "Result"});
        REQUIRE(session.draft().document.meshes.size() == 1);
        CHECK(session.validate().valid());
        const auto model = session.preview(ModelPreviewKind::Compiled);
        if (kind == BooleanKind::Intersection) {
            CHECK_FALSE(model->bounds);
        } else {
            REQUIRE(model->bounds);
            CHECK(model->bounds->minimum.x == -4);
            CHECK(model->bounds->maximum.x == (kind == BooleanKind::Union ? 12 : 4));
        }
    }
    SECTION("Open operand") {
        session.execute(AddPrimitive{PrimitiveKind::Plane, "Second", {8, 8, 8}});
        CHECK_THROWS_AS(session.execute(BooleanModel{BooleanKind::Union, std::string("First"), std::string("Second"), "Result"}),
                        ForgeError);
        CHECK(session.draft().document.meshes.size() == 2);
    }
}

TEST_CASE("Forge generic rig and clip commands replay, preview and compile without changing native cache bytes",
          "[forge][generic-animation]") {
    const CacheFixture fixture;
    const eld::cache::Cache cache(fixture.root);
    const auto initial = fixture.snapshot();
    const auto recipe = CommandReader{}.read(R"({
      "format":"eldoria.forge","version":1,"target":{"type":"new_model"},"commands":[
        {"type":"primitive","kind":"cube","name":"Avatar"},
        {"type":"select_geometry","save_as":"skin","mesh":"Avatar","element":"vertex","query":{"type":"all"}},
        {"type":"animation_create_skeleton","name":"Rig"},
        {"type":"animation_add_joint","skeleton":"Rig","name":"Root"},
        {"type":"animation_add_joint","skeleton":"Rig","name":"Child","parent":"Root"},
        {"type":"animation_add_joint","skeleton":"Rig","name":"Unused"},
        {"type":"animation_remove_joint","skeleton":"Rig","joint":"Unused"},
        {"type":"animation_bind_skin","node":"Avatar","skeleton":"Rig"},
        {"type":"animation_assign_weights","node":"Avatar","vertices":"skin","weights":[{"joint":"Root","weight":1}]},
        {"type":"animation_set_bind_transform","skeleton":"Rig","joint":"Child",
         "bind":{"position":[0,4,0],"rotation":[0,0,0,1],"scale":[1,1,1]}},
        {"type":"animation_reparent_joint","skeleton":"Rig","joint":"Child","parent":null},
        {"type":"animation_create_clip","name":"Walk"},
        {"type":"animation_set_duration","clip":"Walk","seconds":0.12},
        {"type":"animation_add_track","track":{"clip":"Walk","node":"Root","property":"translation"},"interpolation":"linear"},
        {"type":"animation_set_interpolation","track":{"clip":"Walk","node":"Root","property":"translation"},"interpolation":"step"},
        {"type":"animation_add_keyframe","track":{"clip":"Walk","node":"Root","property":"translation"},"key":{"time":0,"value":[0,0,0,0]}},
        {"type":"animation_add_keyframe","track":{"clip":"Walk","node":"Root","property":"translation"},"key":{"time":0.08,"value":[5,0,0,0]}},
        {"type":"animation_move_keyframe","track":{"clip":"Walk","node":"Root","property":"translation"},"from":0.08,"to":0.04},
        {"type":"animation_set_keyframe_value","track":{"clip":"Walk","node":"Root","property":"translation"},"key":{"time":0.04,"value":[4,0,0,0]}},
        {"type":"animation_add_keyframe","track":{"clip":"Walk","node":"Root","property":"translation"},"key":{"time":0.1,"value":[9,0,0,0]}},
        {"type":"animation_remove_keyframe","track":{"clip":"Walk","node":"Root","property":"translation"},"seconds":0.1},
        {"type":"animation_duplicate_clip","clip":"Walk","name":"Copy"},
        {"type":"animation_remove_track","track":{"clip":"Copy","node":"Root","property":"translation"}}
      ]})");
    const auto canonical = CommandWriter{}.write(recipe);
    CHECK(CommandWriter{}.write(CommandReader{}.read(canonical)) == canonical);
    ModelSession first(cache, NewModel{});
    ModelSession replay(cache, NewModel{});
    CommandExecutor{}.execute(first, recipe);
    CommandExecutor{}.execute(replay, CommandReader{}.read(canonical));
    REQUIRE(first.draft().document.skins.size() == 1);
    REQUIRE(first.draft().document.animations.size() == 2);
    CHECK(first.draft().document.animations[1].tracks.empty());
    CHECK(first.draft().document.animations[0].tracks[0].keys[1].value.x == 4);
    CHECK(first.draft().document.animations[0].id == replay.draft().document.animations[0].id);
    CHECK(first.undo());
    CHECK(first.draft().document.nodes.empty());
    CHECK(first.redo());

    auto a = first.previewAnimation(std::string("Walk"));
    auto b = replay.previewAnimation(std::string("Walk"));
    a.player.seekMilliseconds(60);
    b.player.seekMilliseconds(60);
    const auto firstObject = a.object();
    const auto replayObject = b.object();
    REQUIRE(firstObject.model);
    REQUIRE(firstObject.pose);
    CHECK(firstObject.pose->meshes()[0].palette[0].m[3][0] == Catch::Approx(4.0f));
    CHECK(replayObject.pose->meshes()[0].palette[0].m[3][0] == firstObject.pose->meshes()[0].palette[0].m[3][0]);
    CHECK(coloredPixels(eld::render::deformModel(firstObject.model, *firstObject.pose)) > 100);
    CHECK(fixture.snapshot() == initial);

    auto bind = first.draft().document;
    bind.animations.clear();
    const eld::graphics::ModelCompileOptions options{.quantizeColor = true};
    native::ModelStore models(cache);
    const auto modelId = models.create(eld::graphics::ModelCompiler{}.compile(bind, options));
    const auto beforeCompile = fixture.snapshot();
    const auto compiled = first.compileAnimation(std::string("Walk"), modelId, options);
    REQUIRE(compiled.frameSet.frames.size() == 2);
    CHECK(compiled.frameDurations == std::vector<std::uint16_t>{2, 4});
    const auto repeated = replay.compileAnimation(std::string("Walk"), modelId, options);
    CHECK(compiled.frameSet == repeated.frameSet);
    CHECK(fixture.snapshot() == beforeCompile);

    const auto bad = CommandReader{}.read(R"({"format":"eldoria.forge","version":1,"target":{"type":"new_model"},
      "commands":[{"type":"animation_reparent_joint","skeleton":"Rig","joint":"Child","parent":"Root"},
                  {"type":"animation_reparent_joint","skeleton":"Rig","joint":"Root","parent":"Child"}]})");
    CHECK_THROWS_AS(CommandExecutor{}.execute(first, bad), ForgeError);
    CHECK(first.compileAnimation(std::string("Walk"), modelId, options).frameSet == compiled.frameSet);
    CHECK(fixture.snapshot() == beforeCompile);

    using eld::assets::animation::FrameStore;
    eld::assets::animation::CreatedFrameSet frames;
    cache.editStaged([&](const auto& staged) {
        frames = FrameStore(staged).createAllocatingIds(compiled.frameSet);
    }, [&](const auto& cold) {
        const auto saved = FrameStore(cold).read(frames.fileId);
        REQUIRE(saved->frames.size() == 2);
        CHECK(saved->frames[1].transforms[0].x == 4);
    });
    CHECK(*models.read(modelId) == eld::graphics::ModelCompiler{}.compile(bind, options));
}


TEST_CASE("Shared model drafts replay collaborative history", "[model-forge][shared-model]") {
    using namespace eld::forge;
    using Json = nlohmann::json;
    const CacheFixture fixture;
    const auto before = fixture.snapshot();
    const LiveServiceOptions options{fixture.root, fixture.root / "live",
        fixture.root / "socket", "editor", {}};
    std::string human, agent;
    {
        live::Workspace workspace(options);
        human = workspace.run({{"op","join"},{"agent","editor"}}).at("session").get<std::string>();
        agent = workspace.run({{"op","join"},{"agent","agent"}}).at("session").get<std::string>();
        const auto run = [&](Json request) {
            const auto result = workspace.run(request);
            INFO(result.dump());
            REQUIRE(result.at("ok") == true);
            return result;
        };
        run({{"op","open"},{"session",human},{"id","open-model"},
            {"draft","model"},{"shared",true},{"target",{{"type","new_model"}}}});
        const auto commands = Json::parse(Watchpost).at("commands");
        run({{"op","apply"},{"session",human},{"id","cube"},{"draft","model"},
            {"revision",std::uint64_t{0}},{"commands",Json::array({commands.at(0)})}});
        const auto faces = workspace.modelInspection("model").draft().document.meshes.at(0).faces.size();
        run({{"op","apply"},{"session",agent},{"id","extrude"},{"draft","model"},
            {"revision",std::uint64_t{1}},{"commands",Json::array({commands.at(1),commands.at(2)})}});
        CHECK(workspace.modelInspection("model").draft().document.meshes.at(0).faces.size() > faces);
        CHECK(workspace.run({{"op","undo"},{"session",human},{"id","denied"},
            {"draft","model"},{"revision",std::uint64_t{2}}}).at("ok") == false);
        run({{"op","history_policy"},{"session",human},{"id","policy"},
            {"draft","model"},{"revision",std::uint64_t{2}},{"policy","collaborative"}});
        run({{"op","undo"},{"session",human},{"id","undo"},{"draft","model"},{"revision",std::uint64_t{3}}});
        CHECK(workspace.modelInspection("model").draft().document.meshes.at(0).faces.size() == faces);
        run({{"op","redo"},{"session",agent},{"id","redo"},{"draft","model"},{"revision",std::uint64_t{4}}});
        CHECK(workspace.modelRevision("model")->revision == 5);
    }
    {
        live::Workspace recovered(options);
        REQUIRE(recovered.modelRevision("model"));
        CHECK(recovered.modelRevision("model")->revision == 5);
        CHECK(recovered.modelInspection("model").draft().document.meshes.at(0).faces.size() == 10);
    }
    CHECK(fixture.snapshot() == before);
}

TEST_CASE("Committed model is selectable in the project overlay and exports only after delivery", "[model-forge][shared-model]") {
    using namespace eld::forge;
    using Json=nlohmann::json;
    const CacheFixture fixture;
    const auto before=fixture.snapshot();
    const LiveServiceOptions options{fixture.root,fixture.root/"live",fixture.root/"socket","editor",{}};
    native::ModelId assigned{};
    {
        live::Workspace workspace(options);
        const auto editor=workspace.localEditorSession();
        const auto run=[&](Json request) {
            request["session"]=editor;
            const auto result=workspace.run(request);
            INFO(result.dump());
            REQUIRE(result.at("ok")==true);
            return result;
        };
        run({{"op","open"},{"id","open-model"},{"draft","model"},{"shared",true},{"target",{{"type","new_model"}}}});
        const auto command=Json::parse(Watchpost).at("commands").at(0);
        run({{"op","apply"},{"id","cube"},{"draft","model"},{"revision",0},{"commands",Json::array({command})}});
        CHECK(run({{"op","export-plan"}}).at("plan").at("steps").empty());
        const auto receipt=run({{"op","deliver"},{"id","commit-model"},{"draft","model"},{"revision",1}});
        assigned=receipt.at("assets").at(0).at("ids").at(0).get<native::ModelId>();
        REQUIRE(workspace.publishedAssets().size()==1);
        CHECK(std::get<StoredModel>(workspace.publishedAssets().front().identity).id==assigned);
        CHECK(native::ModelStore(workspace.projectCache()).contains(assigned));
        CHECK_FALSE(native::ModelStore(eld::cache::Cache(fixture.root)).contains(assigned));
        CHECK(workspace.status().at("drafts").at("model").at("delivered")==true);
        CHECK(run({{"op","export-plan"}}).at("plan").at("steps").size()==1);
    }
    {
        live::Workspace recovered(options);
        CHECK(native::ModelStore(recovered.projectCache()).contains(assigned));
        CHECK(recovered.status().at("drafts").at("model").at("delivered")==true);
    }
    CHECK(fixture.snapshot()==before);
}

TEST_CASE("Fitted component copies match native bounds without modifying the donor or reference", "[model-forge][shared-model]") {
    using namespace eld::forge;
    using Json=nlohmann::json;
    const CacheFixture fixture;
    const eld::cache::Cache cache(fixture.root);
    native::Model donor,reference;
    donor.vertices={{-4,-8,-2,3},{4,-8,-2,3},{0,0,-2,3},{0,-4,6,3}};
    donor.faces={{0,1,2,4270},{0,3,1,4270},{1,3,2,4270},{2,3,0,4270}};
    reference=donor;
    for (auto& v:reference.vertices) {
        v.x=v.x*2+24; v.y=v.y*3-72; v.z=v.z+6;
    }
    native::ModelStore store(cache);
    const auto sourceId=store.create(donor),referenceId=store.create(reference);
    const auto before=fixture.snapshot();
    const auto target=ModelTarget{FittedModel{sourceId,referenceId}};
    const auto recipe=CommandSequence{target,{}};
    const auto encoded=CommandWriter{}.write(recipe);
    CHECK(CommandWriter{}.write(CommandReader{}.read(encoded))==encoded);

    auto fitted=eld::graphics::fitNativeComponent(donor,reference);
    CHECK(fitted.faces==donor.faces);
    CHECK(fitted.vertices.front().skin==donor.vertices.front().skin);
    const auto expected=eld::graphics::componentBounds(reference);
    REQUIRE(expected);
    REQUIRE(eld::graphics::componentBounds(fitted));
    CHECK(eld::graphics::componentBounds(fitted)->min==expected->min);
    CHECK(eld::graphics::componentBounds(fitted)->max==expected->max);
    auto flat=donor;
    for (auto& v:flat.vertices) v.x=0;
    CHECK_THROWS_AS(eld::graphics::fitNativeComponent(flat,reference),std::invalid_argument);

    const LiveServiceOptions options{fixture.root,fixture.root/"live-fit",fixture.root/"fit.sock","editor",{}};
    native::ModelId newId{};
    {
        live::Workspace workspace(options);
        const auto session=workspace.localEditorSession();
        const auto open=workspace.run({{"op","open"},{"session",session},{"draft","fitted"},{"id","fit-open"},
            {"shared",true},{"target",Json::parse(encoded).at("target")}});
        INFO(open.dump());
        REQUIRE(open.at("ok")==true);
        const auto revision=workspace.modelRevision("fitted");
        REQUIRE(revision);
        const auto done=workspace.run({{"op","deliver"},{"session",session},{"draft","fitted"},{"id","fit-deliver"},
            {"revision",revision->revision}});
        INFO(done.dump());
        REQUIRE(done.at("ok")==true);
        newId=done.at("assets").back().at("ids").at(0).get<native::ModelId>();
        CHECK(newId!=sourceId);
        CHECK(newId!=referenceId);
        const auto project=native::ModelStore(workspace.projectCache()).read(newId);
        REQUIRE(eld::graphics::componentBounds(*project));
        CHECK(eld::graphics::componentBounds(*project)->min==expected->min);
        CHECK(eld::graphics::componentBounds(*project)->max==expected->max);
        CHECK_FALSE(store.contains(newId));
    }
    {
        live::Workspace recovered(options);
        REQUIRE(native::ModelStore(recovered.projectCache()).contains(newId));
    }
    CHECK(*store.read(sourceId)==donor);
    CHECK(*store.read(referenceId)==reference);
    CHECK(fixture.snapshot()==before);
}


TEST_CASE("Native-ready face texture edits use real encodings and preserve unselected faces", "[forge][model-forge]") {
    native::Model original;
    original.vertices={{0,0,0},{16,0,0},{0,0,16},{16,0,16}};
    original.faces={{.a=0,.b=1,.c=2,.color=1234},{.a=1,.b=3,.c=2,.color=1234}};
    ModelDraft draft{eld::graphics::ModelDocumentBuilder{}.build(original)};
    const auto& mesh=draft.document.meshes.front();
    const auto face=mesh.faces.front().id;
    apply(draft,SelectGeometry{"one",mesh.id,ElementKind::Face,GeometryIds{{face}}});

    const CommandSequence commands{ModelTarget{NewModel{}},{
        ModelCommand{RetextureFaces{"one",7,true}},
        ModelCommand{RetextureFaces{"one",std::nullopt}}
    }};
    const auto encoded=CommandWriter{}.write(commands);
    const auto replay=CommandReader{}.read(encoded);
    CHECK(CommandWriter{}.write(replay)==encoded);
    const auto& retexture=std::get<RetextureFaces>(std::get<ModelCommand>(replay.commands.front()));
    CHECK(retexture.texture==7);
    CHECK(retexture.prepareNative);
    const auto& remove=std::get<RetextureFaces>(std::get<ModelCommand>(replay.commands.back()));
    CHECK_FALSE(remove.texture.has_value());

    apply(draft,retexture);
    draft.document.validate();
    eld::graphics::ModelCompileOptions options;
    options.textures.emplace(draft.document.textures.back().id,eld::graphics::NativeTextureBinding{7,true});
    const auto applied=eld::graphics::ModelCompiler{}.compile(draft.document,options);
    REQUIRE(applied.faces.size()==2);
    CHECK(applied.faces[0].textureId==7);
    CHECK_FALSE(applied.faces[1].textureId.has_value());
    CHECK(applied.faces[1].color==1234);
    const auto payload=native::ModelEncoder{}.encode(applied);
    eld::binary::BinaryLayout layout;
    const auto decoded=native::ModelDecoder{}.decode(payload,&layout);
    CHECK(layout.covers(payload.size()));
    CHECK(decoded.faces[0].textureId==7);

    apply(draft,remove);
    const auto removed=eld::graphics::ModelCompiler{}.compile(draft.document,options);
    CHECK_FALSE(removed.faces[0].textureId.has_value());
    CHECK_FALSE(removed.faces[1].textureId.has_value());
    CHECK(removed.faces[1].color==1234);
}

TEST_CASE("Editor model document checkpoints restore saved content without erasing collaborators", "[model-forge][shared-model][document-save]") {
    using Json=nlohmann::json;
    const CacheFixture fixture;
    const auto before=fixture.snapshot();
    const LiveServiceOptions options{fixture.root,fixture.root/"document-state",fixture.root/"document.sock","editor",{}};
    {
        live::Workspace workspace(options);
        const auto human=workspace.localEditorSession();
        const auto agent=workspace.run({{"op","join"},{"agent","agent"}}).at("session").get<std::string>();
        const auto run=[&](Json request) {
            const auto result=workspace.run(request);
            INFO(result.dump());
            REQUIRE(result.at("ok")==true);
            return result;
        };
        run({{"op","open"},{"session",human},{"draft","working"},{"id","open-working"},
            {"shared",true},{"document",true},{"target",{{"type","new_model"}}}});
        CHECK(workspace.status().at("drafts").at("working").at("document_dirty")==true);
        const auto commands=Json::parse(Watchpost).at("commands");
        run({{"op","apply"},{"session",human},{"draft","working"},{"id","cube"},
            {"revision",std::uint64_t{0}},{"commands",Json::array({commands.at(0)})}});
        const auto originalFaces=workspace.modelInspection("working").draft().document.meshes.at(0).faces.size();
        run({{"op","save_document"},{"session",human},{"draft","working"},{"id","save-working"},{"revision",std::uint64_t{1}}});
        CHECK(workspace.status().at("drafts").at("working").at("document_dirty")==false);
        run({{"op","apply"},{"session",human},{"draft","working"},{"id","extrude"},
            {"revision",std::uint64_t{2}},{"commands",Json::array({commands.at(1),commands.at(2)})}});
        CHECK(workspace.modelInspection("working").draft().document.meshes.at(0).faces.size()>originalFaces);
        run({{"op","discard_document"},{"session",human},{"draft","working"},{"id","discard-unsaved"},{"revision",std::uint64_t{3}}});
        CHECK(workspace.modelInspection("working").draft().document.meshes.at(0).faces.size()==originalFaces);
        CHECK(workspace.status().at("drafts").at("working").at("document_dirty")==false);

        run({{"op","apply"},{"session",agent},{"draft","working"},{"id","agent-extrude"},
            {"revision",std::uint64_t{4}},{"commands",Json::array({commands.at(1),commands.at(2)})}});
        CHECK_FALSE(workspace.run({{"op","discard_document"},{"session",human},{"draft","working"},
            {"id","preserve-agent"},{"revision",std::uint64_t{5}}}).at("ok").get<bool>());
        CHECK(workspace.modelInspection("working").draft().document.meshes.at(0).faces.size()>originalFaces);
        run({{"op","save_document"},{"session",human},{"draft","working"},{"id","save-agent"},{"revision",std::uint64_t{5}}});
        run({{"op","open"},{"session",human},{"draft","throwaway"},{"id","open-throwaway"},
            {"shared",true},{"document",true},{"target",{{"type","new_model"}}}});
        const auto removed=run({{"op","discard_document"},{"session",human},{"draft","throwaway"},
            {"id","discard-new"},{"revision",std::uint64_t{0}}});
        CHECK(removed.at("removed")==true);
        CHECK_FALSE(workspace.modelRevision("throwaway").has_value());
    }
    {
        live::Workspace recovered(options);
        CHECK_FALSE(recovered.modelRevision("throwaway").has_value());
        REQUIRE(recovered.modelRevision("working"));
        CHECK(recovered.modelRevision("working")->revision==6);
        CHECK(recovered.status().at("drafts").at("working").at("document_dirty")==false);
        CHECK(recovered.modelInspection("working").draft().document.meshes.at(0).faces.size()==10);
    }
    CHECK(fixture.snapshot()==before);
}

TEST_CASE("Document lifecycle distinguishes crash recovery from explicit Save", "[forge][document-save]") {
    using namespace eld::forge::live;
    DocumentLifecycle state;
    CHECK(state.discard(false)==DocumentDiscard::Unmanaged);
    state.open(true);
    CHECK(state.discard(false)==DocumentDiscard::Remove);
    state.edited(true);
    state.saved();
    CHECK(state.discard(true)==DocumentDiscard::Keep);
    state.edited(true);
    CHECK(state.discard(true)==DocumentDiscard::Restore);
    state.edited(false);
    CHECK(state.discard(true)==DocumentDiscard::CollaboratorConflict);
    state.saved();
    CHECK(state.discard(true)==DocumentDiscard::Keep);
}
