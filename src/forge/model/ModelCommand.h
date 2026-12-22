#pragma once

#include <string>
#include <variant>
#include <vector>

#include "graphics/model/document/ModelDocument.h"
#include "model/AnimationCommands.h"

namespace eld::forge {

enum class PrimitiveKind { Cube, Plane, Sphere, Cylinder, Cone, Torus };

struct AddPrimitive {
    PrimitiveKind kind;
    std::string name;
    math::Vec3 size{16, 16, 16};
    std::uint16_t segments = 12;
    std::uint16_t rings = 8;
    // Explicit opt-in preserves the winding of older serialized recipes.
    bool faceUp = false;
};

// A sweep follows section centres in authoring coordinates. The two
// radii lie in the parallel-transported plane normal to the centre line.
struct SweepSection {
    math::Vec3 center;
    float radiusU = 8;
    float radiusV = 8;
};

enum class OrganicKind { Tree, Rock, Crown, Sweep };
struct AddOrganic {
    OrganicKind kind = OrganicKind::Tree;
    std::string name;
    std::uint32_t seed = 1;
    std::uint16_t sides = 7;
    float variation = .55f;
    math::Vec3 base{};
    std::uint16_t sink = 0;
    std::uint16_t count = 4;
    std::optional<math::Vec3> size;
    std::optional<math::Vec3> color;
    std::optional<math::Vec3> leaves;
    std::vector<SweepSection> sections;
};

enum class ElementKind { Vertex, Edge, Face };

struct AllGeometry {};
struct GeometryIds { std::vector<GeometryId> ids; };
struct ConnectedGeometry { GeometryId seed; };
struct GeometryMaterial { NamedGeometry material; };
struct GeometryBounds { math::Vec3 minimum; math::Vec3 maximum; };
using GeometryQuery = std::variant<AllGeometry, GeometryIds, ConnectedGeometry, GeometryMaterial, GeometryBounds>;

struct SelectGeometry {
    std::string name;
    NamedGeometry mesh;
    ElementKind kind;
    GeometryQuery query;
};

struct TranslateGeometry { math::Vec3 offset; };
struct RotateGeometry { math::Vec3 degrees; math::Vec3 pivot{}; };
struct ScaleGeometry { math::Vec3 factors; math::Vec3 pivot{}; };
struct MirrorGeometry { std::uint8_t axis; float pivot = 0; };
struct AlignGeometry { std::uint8_t axis; float position; };
using GeometryTransform = std::variant<TranslateGeometry, RotateGeometry, ScaleGeometry, MirrorGeometry, AlignGeometry>;

struct TransformGeometry { std::string selection; GeometryTransform transform; };

struct SetNodeTransform {
    GeometryId node;
    math::Vec3 position;
    math::Vec3 degrees;
    math::Vec3 scale{1, 1, 1};
};

struct ExtrudeFaces { std::string selection; math::Vec3 offset; };
struct InsetFaces { std::string selection; float fraction; };
struct SubdivideFaces { std::string selection; };
struct TriangulateFaces { std::string selection; };
struct DeleteFaces { std::string selection; };
struct FillFace { NamedGeometry mesh; std::vector<GeometryId> loop; };
struct BridgeLoops { NamedGeometry mesh; std::vector<GeometryId> first; std::vector<GeometryId> second; };
struct SplitEdges { std::string selection; float fraction = 0.5f; };
struct DissolveEdge { std::string selection; };
struct WeldVertices { std::string selection; GeometryId survivor; float maxDistance = 0; };
struct CollapseEdge { std::string selection; GeometryId survivor; };
struct BevelFaces { std::string selection; float inset; float depth; };
struct LoopCut { std::string selection; };

enum class BooleanKind { Union, Difference, Intersection };
struct BooleanModel {
    BooleanKind kind;
    NamedGeometry first;
    NamedGeometry second;
    std::string name;
    bool keepInputs = false;
};

struct CreateModelMaterial {
    std::string name;
    math::Vec3 color{1, 1, 1};
    double opacity = 1;
};
struct AssignModelMaterial { std::string selection; NamedGeometry material; };
struct RecolorFaces { std::string selection; math::Vec3 color; };
// null removes the texture. prepareNative explicitly replaces RGB tint
// and supplies a default UV basis on previously unmapped triangles.
struct RetextureFaces {
    std::string selection;
    std::optional<assets::image::TextureId> texture;
    bool prepareNative = false;
    bool fitMissingUvs = false;
};

struct FlipFaceNormals { std::string selection; };
struct RecalculateFaceNormals { std::string selection; };
struct DuplicateModelMesh { NamedGeometry mesh; std::string name; };
struct MergeModelMeshes { NamedGeometry destination; NamedGeometry source; };
struct SeparateModelFaces { std::string selection; std::string name; };

struct ProjectFaceUvs { std::string selection; std::uint8_t axis; float unitsPerTile = 1; bool fitU = false; };
struct UnwrapFaceUvs { std::string selection; float padding = 0.05f; };
struct TransformFaceUvs {
    std::string selection;
    math::Vec2 offset{};
    math::Vec2 scale{1, 1};
    float degrees = 0;
};

enum class DeformKind { Bend, Twist, Taper, Inflate, Smooth };
struct DeformGeometry {
    std::string selection;
    DeformKind kind;
    float amount;
    std::uint8_t axis = 1;
};
struct DecimateMesh { NamedGeometry mesh; std::uint32_t maximumFaces; };

using ModelCommand = std::variant<AddPrimitive, SelectGeometry, TransformGeometry, SetNodeTransform,
    ExtrudeFaces, InsetFaces, SubdivideFaces, TriangulateFaces, DeleteFaces, FillFace, BridgeLoops,
    SplitEdges, DissolveEdge, WeldVertices, CollapseEdge, BevelFaces, LoopCut, BooleanModel,
    CreateModelMaterial, AssignModelMaterial, RecolorFaces, RetextureFaces, FlipFaceNormals,
    RecalculateFaceNormals, DuplicateModelMesh, MergeModelMeshes, SeparateModelFaces,
    ProjectFaceUvs, UnwrapFaceUvs, TransformFaceUvs, DeformGeometry, DecimateMesh, AnimationCommand, AddOrganic>;

}
