#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "model/ModelDocument.h"

namespace eld::forge {

struct NewModel { bool operator==(const NewModel&) const = default; };
struct CachedModel { std::uint16_t id; bool operator==(const CachedModel&) const = default; };
struct ImportedModel { std::filesystem::path file; bool operator==(const ImportedModel&) const = default; };
using ModelTarget = std::variant<NewModel, CachedModel, ImportedModel>;

enum class PrimitiveShape { Cube, Plane, Sphere, Cylinder, Cone, Torus };
struct CreatePrimitive {
    PrimitiveShape shape = PrimitiveShape::Cube;
    math::Vec3 size{2, 2, 2};
    math::Vec3 position{};
    std::uint16_t segments = 16;
    std::uint16_t rings = 8;
    float tubeRadius = 0.25f;
};

enum class ModelElement { Vertex, Edge, Face };
struct ModelSelection {
    graphics::ModelElementId mesh;
    ModelElement element;
    std::vector<graphics::ModelElementId> ids;
};

namespace model_command {

struct SelectElements { std::string mesh; ModelElement element; std::vector<graphics::ModelElementId> ids; };
struct SelectByBounds { std::string mesh; ModelElement element; math::Vec3 minimum, maximum; };
struct SelectByMaterial { std::string mesh, material; };
struct SelectConnected { std::string selection; };

struct Translate { std::string target; math::Vec3 displacement; };
struct Rotate { std::string target; math::Vec3 axis, pivot; float radians; };
struct Scale { std::string target; math::Vec3 factors, pivot; };
struct Mirror { std::string target; math::Vec3 normal, point; };
struct Align { std::string target; std::uint8_t axis; float position; };

struct Collapse { std::string selection; };
struct Weld { std::string selection; float distance; };
struct Dissolve { std::string selection; };
struct Split { std::string selection; };
struct Bridge { std::string first, second; std::uint16_t offset = 0; };
struct LoopCut { std::string selection; };
struct Inset { std::string selection; float width; };
struct Subdivide { std::string selection; };
struct Bevel { std::string selection; float width; };
struct Fill { std::string selection; };
struct Extrude { std::string selection; math::Vec3 displacement; };
struct Triangulate { std::string selection; };
struct DeleteFaces { std::string selection; };
struct DuplicateMesh { std::string mesh; };
struct MergeMeshes { std::vector<std::string> targets; };
struct SeparateMesh { std::string mesh; };
struct RecalculateNormals { std::string selection; bool smooth; };
struct FlipNormals { std::string selection; };
struct CreateMaterial { math::Vec3 color; float opacity = 1; };
struct AssignMaterial { std::string selection, material; };
struct Recolor { std::string selection; math::Vec3 color; };
struct Retexture { std::string selection; std::uint16_t texture; };
enum class SolidOperation { Union, Difference, Intersection };
struct BooleanSolid { std::string first, second; SolidOperation operation; };
struct Bend { std::string selection; std::uint8_t axis; math::Vec3 pivot; float curvature; };
struct Twist { std::string selection; std::uint8_t axis; math::Vec3 pivot; float radiansPerUnit; };
struct Taper { std::string selection; std::uint8_t axis; math::Vec3 pivot; float rate; };
struct Inflate { std::string selection; float distance; };
struct Decimate { std::string selection; };
struct Smooth { std::string selection; float amount; std::uint8_t iterations = 1; };
struct ProjectUv { std::string selection; std::uint8_t axis; float unitsPerTile; };
struct UnwrapUv { std::string selection; };
struct TranslateUv { std::string selection; math::Vec2 offset; };
struct RotateUv { std::string selection; math::Vec2 pivot; float radians; };
struct ScaleUv { std::string selection; math::Vec2 factors, pivot; };

}

using ModelAction = std::variant<CreatePrimitive, model_command::SelectElements, model_command::SelectByBounds, model_command::SelectByMaterial, model_command::SelectConnected,
    model_command::Translate, model_command::Rotate, model_command::Scale, model_command::Mirror, model_command::Align, model_command::Extrude, model_command::Collapse, model_command::Weld, model_command::Dissolve, model_command::Split, model_command::Bridge, model_command::LoopCut, model_command::Inset, model_command::Subdivide, model_command::Bevel, model_command::Fill, model_command::Triangulate, model_command::DeleteFaces, model_command::DuplicateMesh, model_command::MergeMeshes, model_command::SeparateMesh,
    model_command::RecalculateNormals, model_command::FlipNormals, model_command::CreateMaterial, model_command::AssignMaterial,
    model_command::Recolor, model_command::Retexture, model_command::BooleanSolid, model_command::Bend, model_command::Twist,
    model_command::Taper, model_command::Inflate, model_command::Smooth, model_command::Decimate, model_command::ProjectUv, model_command::UnwrapUv,
    model_command::TranslateUv, model_command::RotateUv, model_command::ScaleUv>;

struct ModelCommand {
    ModelAction action;
    std::string saveAs;
};

struct ModelCommandResult {
    std::optional<graphics::ModelElementId> mesh, node, material;
    std::optional<ModelSelection> selection;
    std::vector<graphics::ModelElementId> createdMeshes, createdNodes;
};

}
