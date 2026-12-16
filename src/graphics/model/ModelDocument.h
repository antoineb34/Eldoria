#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <variant>
#include <vector>

#include "image/RgbaImage.h"
#include "math/Mat4.h"
#include "math/Vec2.h"

namespace eld::graphics {

// IDs are document-wide, monotonically allocated and never recycled.
// Collections are ordered by ID so independently replayed edits have stable order.
using ModelElementId = std::uint32_t;

namespace model_document {

enum class Shading { Smooth, Flat, Authored };
enum class AlphaMode { Opaque, Mask, Blend };

struct Vertex {
    math::Vec3 position{};
    std::optional<std::uint16_t> deformationGroup;
};

struct Edge {
    ModelElementId a, b;
    bool sharp = false;
    bool seam = false;
};

struct Corner {
    ModelElementId id, vertex, edge;
    std::optional<math::Vec2> uv;
    std::optional<math::Vec3> normal;
    std::optional<math::Vec4> color;
};

struct Face {
    std::vector<Corner> corners;
    std::optional<ModelElementId> material;
    Shading shading = Shading::Smooth;
    std::uint8_t sortPriority = 0;
    std::optional<std::uint16_t> deformationGroup;
    std::optional<ModelElementId> projection;
    bool preserveCollapsedTriangle = false;
    // Retain a source triangle that intentionally has zero area.\n    bool preserveCollapsedTriangle = false;
};

struct TextureProjection {
    // Vertices at the origin, unit U, and unit V of a geometric projection.
    std::array<ModelElementId, 3> basis;
};

struct Mesh {
    std::string name;
    std::map<ModelElementId, Vertex> vertices;
    std::map<ModelElementId, Edge> edges;
    std::map<ModelElementId, Face> faces;
    std::map<ModelElementId, TextureProjection> projections;

    std::vector<ModelElementId> edgesAt(ModelElementId vertex) const;
    std::vector<ModelElementId> facesAt(ModelElementId vertex) const;
    std::vector<ModelElementId> facesUsing(ModelElementId edge) const;
    std::vector<ModelElementId> boundaryEdges() const;
    std::vector<std::vector<ModelElementId>> connectedComponents() const;
};

struct Node {
    std::string name;
    std::optional<ModelElementId> parent;
    // Affine matrix preserves imported transforms including shear.
    math::Mat4 local = math::Mat4::identity();
    std::optional<ModelElementId> mesh;
};

struct Material {
    std::string name;
    math::Vec3 color{1, 1, 1};
    // An authored HSL color retains hue/saturation even at zero lightness.
    std::optional<math::Vec3> hsl;
    float opacity = 1.0f;
    float metallic = 0.0f;
    float roughness = 1.0f;
    math::Vec3 emissive{};
    std::optional<ModelElementId> baseColorTexture, normalTexture;
    AlphaMode alphaMode = AlphaMode::Opaque;
    float alphaCutoff = 0.5f;
    bool doubleSided = false;
    bool unlit = false;
};

struct Texture {
    std::string name;
    std::variant<std::uint16_t, RgbaImage> source;
};

struct Joint {
    std::string name;
    std::optional<ModelElementId> parent;
    math::Mat4 bindTransform = math::Mat4::identity();
};

struct Skeleton {
    std::string name;
    std::map<ModelElementId, Joint> joints;
    std::map<ModelElementId, math::Mat4> worldTransforms() const;
};

struct VertexWeight {
    ModelElementId vertex, joint;
    float weight;
};

struct Skin {
    ModelElementId mesh, skeleton;
    std::map<ModelElementId, math::Mat4> inverseBind;
    std::vector<VertexWeight> weights;
};

enum class Channel { Translation, Rotation, Scale };
enum class Interpolation { Step, Linear };

struct Keyframe {
    float time;
    math::Vec4 value;
};

struct Track {
    ModelElementId target;
    Channel channel;
    Interpolation interpolation;
    std::vector<Keyframe> keyframes;
};

struct AnimationClip {
    std::string name;
    float duration = 0;
    std::vector<Track> tracks;
};

}

class ModelDocument {
public:
    std::map<ModelElementId, model_document::Node> nodes;
    std::map<ModelElementId, model_document::Mesh> meshes;
    std::map<ModelElementId, model_document::Material> materials;
    std::map<ModelElementId, model_document::Texture> textures;
    std::map<ModelElementId, model_document::Skeleton> skeletons;
    std::map<ModelElementId, model_document::Skin> skins;
    std::map<ModelElementId, model_document::AnimationClip> animations;

    ModelElementId allocateId();
    void preserveAllocatedIds(const ModelDocument& past);
    ModelElementId addFace(model_document::Mesh& mesh, std::span<const ModelElementId> vertices);
    void rebuildEdges(model_document::Mesh& mesh);
    std::map<ModelElementId, math::Mat4> worldTransforms() const;
    void validate() const;

private:
    ModelElementId nextId_ = 1;
};

}
