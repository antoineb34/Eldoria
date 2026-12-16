#include "ModelCompiler.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <map>
#include <set>
#include <tuple>

#include "ModelCoordinates.h"
#include "ModelColor.h"
#include "ModelTransforms.h"
#include "TriangulateFace.h"
#include "image/ImageBuilder.h"
#include "image/texture/TextureStore.h"
#include "model/ModelEncoder.h"

namespace eld::graphics {
namespace {

using Kind = ModelCompileErrorKind;
using assets::model::Face;
using assets::model::Model;
using assets::model::Vertex;
using Point = std::array<double, 3>;
using Color = std::array<double, 4>;
using Basis = std::array<std::uint32_t, 3>;
namespace doc = model_document;

constexpr std::size_t NativeCount = std::numeric_limits<std::uint16_t>::max();
constexpr double PositionTolerance = 0.0001;
constexpr double UvTolerance = 0.00001;

[[noreturn]] void fail(Kind kind, const std::string& context, const std::string& message) {
    throw ModelCompileError(kind, context + ": " + message);
}

Vertex nativeVertex(Point point, std::optional<std::uint8_t> skin,
                    Kind kind, const std::string& context) {
    // ModelBuilder maps native (x, y, z) to (x, -y, z). Its inverse is the same reflection.
    point[1] = -point[1];
    std::array<float, 3> native{};
    for (std::size_t axis = 0; axis < point.size(); ++axis) {
        const double rounded = std::round(point[axis]);
        if (!std::isfinite(point[axis]) || std::abs(rounded) >= 536870912.0 ||
            std::abs(rounded - point[axis]) > PositionTolerance ||
            static_cast<double>(static_cast<float>(rounded)) != rounded) {
            fail(kind, context, "coordinate does not resolve to an exactly stored native integer");
        }
        native[axis] = static_cast<float>(rounded);
    }
    return {native[0], native[1], native[2], skin};
}

std::uint16_t nativeColor(const Color& color) {
    const auto [low, high] = std::minmax({color[0], color[1], color[2]});
    const double light = (high + low) / 2.0;
    const double delta = high - low;
    double hue = 0.0;
    double saturation = 0.0;
    if (delta > 0.0) {
        saturation = delta / (1.0 - std::abs(2.0 * light - 1.0));
        if (high == color[0]) {
            hue = (color[1] - color[2]) / delta;
        } else if (high == color[1]) {
            hue = 2.0 + (color[2] - color[0]) / delta;
        } else {
            hue = 4.0 + (color[0] - color[1]) / delta;
        }
        if (hue < 0) {
            hue += 6.0;
        }
    }
    const auto h = static_cast<unsigned>(std::lround(hue * (64.0 / 6.0))) % 64;
    const auto s = std::clamp(std::lround(saturation * 7), 0L, 7L);
    const auto l = std::clamp(std::lround(light * 127), 0L, 127L);
    return static_cast<std::uint16_t>((h << 10) | (s << 7) | l);
}

using UV = std::array<float, 2>;
using FaceUv = std::array<UV, 3>;

struct PendingMapping {
    std::size_t face;
    FaceUv uv;
    std::string context;
};

using VertexKey = std::tuple<float, float, float, std::optional<std::uint8_t>>;

VertexKey vertexKey(const Vertex& v) {
    return {v.x, v.y, v.z, v.skin};
}

Point point(const Vertex& v) {
    return {v.x, -v.y, v.z};
}

std::array<Point, 3> inverseUv(const std::array<Point, 3>& positions, const FaceUv& uv,
                               const std::string& context) {
    const double u0 = uv[0][0], v0 = uv[0][1];
    const double du = uv[1][0] - u0, dv = uv[1][1] - v0;
    const double eu = uv[2][0] - u0, ev = uv[2][1] - v0;
    const double divisor = du * ev - dv * eu;
    if (std::abs(divisor) <= 1e-12) {
        fail(Kind::Texture, context, "texture coordinates define a singular basis");
    }

    const std::array<UV, 3> canonical{{{0, 0}, {1, 0}, {0, 1}}};
    std::array<Point, 3> basis{};
    for (std::size_t corner = 0; corner < basis.size(); ++corner) {
        const double u = canonical[corner][0] - u0;
        const double v = canonical[corner][1] - v0;
        const double first = (u * ev - v * eu) / divisor;
        const double second = (du * v - dv * u) / divisor;
        for (std::size_t axis = 0; axis < 3; ++axis) {
            basis[corner][axis] = positions[0][axis] +
                first * (positions[1][axis] - positions[0][axis]) +
                second * (positions[2][axis] - positions[0][axis]);
        }
    }
    return basis;
}

bool nondegenerate(const Vertex& a, const Vertex& b, const Vertex& c) {
    const Point u{double(b.x) - a.x, double(b.y) - a.y, double(b.z) - a.z};
    const Point v{double(c.x) - a.x, double(c.y) - a.y, double(c.z) - a.z};
    return u[0] * v[1] != u[1] * v[0] || u[1] * v[2] != u[2] * v[1] || u[2] * v[0] != u[0] * v[2];
}

Basis basisVertices(Model& model, const Basis& corners, const PendingMapping& pending,
                    std::map<VertexKey, std::uint32_t>& vertices) {
    const std::array positions{
        point(model.vertices[corners[0]]), point(model.vertices[corners[1]]), point(model.vertices[corners[2]])
    };
    const auto basis = inverseUv(positions, pending.uv, pending.context);
    const auto skin = model.vertices[corners[0]].skin;
    const bool uniform = std::ranges::all_of(corners, [&](auto index) { return model.vertices[index].skin == skin; });
    Basis indices{};
    for (std::size_t axis = 0; axis < basis.size(); ++axis) {
        const auto vertex = nativeVertex(basis[axis], skin, Kind::Texture, pending.context);
        const auto corner = std::ranges::find_if(corners, [&](auto index) {
            return point(model.vertices[index]) == point(vertex);
        });
        if (corner != corners.end()) {
            indices[axis] = vertices.at(vertexKey(model.vertices[*corner]));
        } else if (!uniform) {
            fail(Kind::Texture, pending.context, "skinned texture basis would mix independently moving groups");
        } else if (const auto found = vertices.find(vertexKey(vertex)); found != vertices.end()) {
            indices[axis] = found->second;
        } else {
            if (skin || model.vertices.size() == NativeCount) {
                fail(Kind::Texture, pending.context, "texture basis needs an unavailable native vertex");
            }
            indices[axis] = static_cast<std::uint32_t>(model.vertices.size());
            model.vertices.push_back(vertex);
            vertices.emplace(vertexKey(vertex), indices[axis]);
        }
    }
    return indices;
}

void resolveMappings(Model& model, const std::vector<PendingMapping>& pending) {
    if (pending.empty()) {
        return;
    }
    std::map<VertexKey, std::uint32_t> vertices;
    for (std::size_t index = 0; index < model.vertices.size(); ++index) {
        vertices.try_emplace(vertexKey(model.vertices[index]), static_cast<std::uint32_t>(index));
    }
    std::map<Basis, std::uint32_t> mappings;
    for (std::size_t i = 0; i < model.textureMappings.size() && i < 64; ++i) {
        const auto& mapping = model.textureMappings[i];
        mappings.try_emplace(Basis{mapping.originVertex, mapping.uVertex, mapping.vVertex}, static_cast<std::uint32_t>(i));
    }
    for (const auto& entry : pending) {
        auto& face = model.faces[entry.face];
        const Basis corners{face.a, face.b, face.c};
        const auto indices = basisVertices(model, corners, entry, vertices);
        const auto origin = toGraphicsPosition(model.vertices[indices[0]]);
        const auto u = toGraphicsPosition(model.vertices[indices[1]]);
        const auto v = toGraphicsPosition(model.vertices[indices[2]]);
        if (!nondegenerate(model.vertices[indices[0]], model.vertices[indices[1]], model.vertices[indices[2]])) {
            fail(Kind::Texture, entry.context, "native texture basis collapses");
        }
        for (std::size_t corner = 0; corner < corners.size(); ++corner) {
            const auto projected = projectUv(toGraphicsPosition(model.vertices[corners[corner]]), origin, u, v);
            if (!std::isfinite(projected.x) || !std::isfinite(projected.y) ||
                std::abs(projected.x - entry.uv[corner][0]) > UvTolerance ||
                std::abs(projected.y - entry.uv[corner][1]) > UvTolerance) {
                fail(Kind::Texture, entry.context, "integer basis does not reproduce the requested UVs");
            }
        }
        const auto [found, inserted] = mappings.try_emplace(indices, static_cast<std::uint32_t>(model.textureMappings.size()));
        if (inserted) {
            if (model.textureMappings.size() == 64) {
                fail(Kind::NativeLimit, entry.context, "texture references exceed the six-bit mapping index");
            }
            model.textureMappings.push_back({indices[0], indices[1], indices[2]});
        }
        face.textureMappingIndex = found->second;
    }
}

std::optional<std::uint8_t> nativeGroup(std::optional<std::uint16_t> group, const std::string& context) {
    if (!group) {
        return {};
    }
    if (*group > 255) {
        fail(Kind::Skin, context, "deformation group exceeds the native byte range");
    }
    return static_cast<std::uint8_t>(*group);
}

Color cornerColor(const doc::Material& material, const doc::Corner& corner) {
    const auto color = corner.color.value_or(math::Vec4{1, 1, 1, 1});
    return {double(material.color.x) * color.x, double(material.color.y) * color.y,
            double(material.color.z) * color.z,
            material.alphaMode == doc::AlphaMode::Opaque ? 1.0 : double(material.opacity) * color.w};
}

struct CompiledMaterial {
    std::uint16_t color;
    std::uint8_t alpha;
    std::optional<std::uint16_t> texture;
};

CompiledMaterial compileMaterial(const ModelDocument& document, const doc::Face& face,
                                 const std::array<std::size_t, 3>& corners,
                                 const assets::image::TextureStore* textures, const std::string& context) {
    const auto material = face.material ? document.materials.at(*face.material) : doc::Material{};
    if (material.metallic != 0 || material.roughness != 1 || material.normalTexture ||
        material.emissive.length() != 0 || material.unlit || material.doubleSided) {
        fail(Kind::Material, context, "native format cannot represent the selected material properties");
    }
    std::optional<std::uint16_t> texture;
    if (material.baseColorTexture) {
        const auto& source = document.textures.at(*material.baseColorTexture).source;
        const auto* id = std::get_if<std::uint16_t>(&source);
        if (!id) {
            fail(Kind::Texture, context, "publish and resolve the imported image before compiling");
        }
        texture = *id;
        if (textures || !face.projection) {
            const auto image = textures ? textures->find(*id) : nullptr;
            if (!image) {
                fail(Kind::Texture, context, "referenced texture is unavailable");
            }
            if (material.alphaMode == doc::AlphaMode::Opaque) {
                const auto pixels = ImageBuilder{}.build(*image, ImageBounds::Canvas).pixels;
                if (pixels.empty() || !std::ranges::all_of(pixels, [](auto p) { return p.alpha == 255; })) {
                    fail(Kind::Material, context, "opaque mode cannot ignore texture cutouts");
                }
            }
        }
    }
    if (material.alphaMode == doc::AlphaMode::Mask && (!texture || material.alphaCutoff != 0.5f)) {
        fail(Kind::Material, context, "native masking requires a texture and the default cutoff");
    }

    const auto color = cornerColor(material, face.corners[corners[0]]);
    for (const auto corner : corners) {
        if (face.corners[corner].normal || face.shading == doc::Shading::Authored) {
            fail(Kind::Material, context, "native format derives normals and cannot encode authored normals");
        }
        if (cornerColor(material, face.corners[corner]) != color) {
            fail(Kind::Material, context, "native faces cannot interpolate vertex color");
        }
    }
    if (texture && (color[0] != 1 || color[1] != 1 || color[2] != 1 ||
                    (material.alphaMode == doc::AlphaMode::Mask && color[3] != 1))) {
        fail(Kind::Material, context, "native textures cannot be tinted or modulate a cutout");
    }
    auto packed = nativeColor(color);
    if (material.hsl) {
        const auto hsl = *material.hsl;
        const auto authored = hslToRgb(hsl);
        if (color[0] == authored.x && color[1] == authored.y && color[2] == authored.z) {
            packed = static_cast<std::uint16_t>(((std::lround(hsl.x * 64) % 64) << 10) |
                                               (std::lround(hsl.y * 7) << 7) | std::lround(hsl.z * 127));
        }
    }
    return {texture.value_or(packed), static_cast<std::uint8_t>(std::lround((1.0 - color[3]) * 255)), texture};
}

bool matchesProjection(const Model& model, std::uint32_t id, const Basis& corners, const FaceUv& uv,
                       const doc::Mesh& mesh, const doc::Face& face, const std::array<std::size_t, 3>& loop) {
    const auto& mapping = model.textureMappings[id];
    const auto origin = toGraphicsPosition(model.vertices[mapping.originVertex]);
    const auto u = toGraphicsPosition(model.vertices[mapping.uVertex]);
    const auto v = toGraphicsPosition(model.vertices[mapping.vVertex]);
    const auto& source = mesh.projections.at(*face.projection).basis;
    // Compare in mesh-local space first. An authored projection follows the geometry on transform.
    const auto local = [&](auto vertex) { return mesh.vertices.at(vertex).position; };
    for (std::size_t i = 0; i < corners.size(); ++i) {
        const auto authored = projectUv(local(face.corners[loop[i]].vertex), local(source[0]), local(source[1]), local(source[2]));
        const auto result = projectUv(toGraphicsPosition(model.vertices[corners[i]]), origin, u, v);
        if ((std::abs(authored.x - uv[i][0]) > UvTolerance || std::abs(authored.y - uv[i][1]) > UvTolerance) &&
            (std::abs(result.x - uv[i][0]) > UvTolerance || std::abs(result.y - uv[i][1]) > UvTolerance)) {
            return false;
        }
    }
    return true;
}

std::map<ModelElementId, std::uint16_t> compileSkin(const ModelDocument& document, ModelElementId mesh,
                                                      const math::Mat4& transform) {
    const auto skin = std::ranges::find_if(document.skins, [&](const auto& entry) { return entry.second.mesh == mesh; });
    if (skin == document.skins.end()) {
        return {};
    }
    if (std::ranges::count_if(document.skins, [&](const auto& entry) { return entry.second.mesh == mesh; }) != 1) {
        fail(Kind::Skin, "Mesh", "multiple skin bindings cannot be encoded");
    }
    const auto& binding = skin->second;
    const auto joints = document.skeletons.at(binding.skeleton).worldTransforms();
    std::map<ModelElementId, std::uint16_t> groups;
    for (const auto& weight : binding.weights) {
        const auto joint = joints.find(weight.joint);
        const auto ordinal = std::distance(joints.begin(), joint);
        if (ordinal > 255 || weight.weight != 1 || !groups.emplace(weight.vertex, ordinal).second) {
            fail(Kind::Skin, "Vertex " + std::to_string(weight.vertex), "requires one full-weight joint in group range 0–255");
        }
        const auto inverse = binding.inverseBind.find(weight.joint);
        const auto pose = inverse == binding.inverseBind.end() ? joint->second : inverse->second * joint->second;
        for (unsigned column = 0; column < 4; ++column) {
            for (unsigned row = 0; row < 4; ++row) {
                if (std::abs(pose.m[column][row] - transform.m[column][row]) > PositionTolerance) {
                    fail(Kind::Skin, "Mesh", "skin bind pose differs from the mesh transform");
                }
            }
        }
    }
    if (groups.size() != document.meshes.at(mesh).vertices.size()) {
        fail(Kind::Skin, "Mesh", "native skinning must bind every vertex");
    }
    return groups;
}

void compileMesh(const ModelDocument& document, ModelElementId meshId, const math::Mat4& transform,
                 const assets::image::TextureStore* textures, Model& result, std::vector<PendingMapping>& pending) {
    const auto& mesh = document.meshes.at(meshId);
    const auto groups = compileSkin(document, meshId, transform);
    if (determinant(transform) == 0) {
        fail(Kind::Coordinate, "Node", "native model transform is singular");
    }
    if (mesh.vertices.size() > NativeCount - result.vertices.size()) {
        fail(Kind::NativeLimit, "Mesh", "too many native vertices");
    }
    std::map<ModelElementId, std::uint32_t> vertices;
    for (const auto& [id, vertex] : mesh.vertices) {
        const auto context = "Vertex " + std::to_string(id);
        vertices.emplace(id, static_cast<std::uint32_t>(result.vertices.size()));
        if (vertex.deformationGroup && !groups.empty()) {
            fail(Kind::Skin, context, "vertex defines both a discrete group and skeletal weights");
        }
        const auto group = groups.empty() ? vertex.deformationGroup : std::optional{groups.at(id)};
        result.vertices.push_back(nativeVertex(transformed(transform, vertex.position),
                                               nativeGroup(group, context), Kind::Coordinate, context));
    }

    std::map<ModelElementId, std::uint32_t> projections;
    for (const auto& [id, projection] : mesh.projections) {
        if (result.textureMappings.size() == 255) {
            fail(Kind::NativeLimit, "Mesh", "too many native texture projections");
        }
        projections.emplace(id, static_cast<std::uint32_t>(result.textureMappings.size()));
        const auto& [a, b, c] = projection.basis;
        result.textureMappings.push_back({vertices.at(a), vertices.at(b), vertices.at(c)});
    }

    for (const auto& [id, source] : mesh.faces) {
        const auto context = "Face " + std::to_string(id);
        std::vector<std::array<std::size_t, 3>> triangles;
        try {
            triangles = source.preserveCollapsedTriangle && source.corners.size() == 3
                ? std::vector<std::array<std::size_t, 3>>{{{0, 1, 2}}} : triangulateFace(mesh, source);
        } catch (const std::invalid_argument& error) {
            fail(Kind::Primitive, context, error.what());
        }
        for (auto loop : triangles) {
            if (result.faces.size() == NativeCount) {
                fail(Kind::NativeLimit, context, "too many native faces");
            }
            if (determinant(transform) < 0) {
                std::swap(loop[1], loop[2]);
            }
            const Basis corners{vertices.at(source.corners[loop[0]].vertex),
                                vertices.at(source.corners[loop[1]].vertex),
                                vertices.at(source.corners[loop[2]].vertex)};
            if (!source.preserveCollapsedTriangle &&
                !nondegenerate(result.vertices[corners[0]], result.vertices[corners[1]], result.vertices[corners[2]])) {
                fail(Kind::Primitive, context, "triangle collapses in target coordinates");
            }

            const auto material = compileMaterial(document, source, loop, textures, context);
            Face face{.a = corners[0], .b = corners[1], .c = corners[2], .color = material.color,
                      .priority = source.sortPriority, .alpha = material.alpha,
                      .renderType = static_cast<std::uint8_t>(source.shading == doc::Shading::Flat),
                      .skin = nativeGroup(source.deformationGroup, context),
                      .textureId = material.texture, .textureMappingIndex = {}};
            if (material.texture) {
                FaceUv uv{};
                for (std::size_t corner = 0; corner < 3; ++corner) {
                    const auto& value = source.corners[loop[corner]].uv;
                    if (!value) {
                        fail(Kind::Texture, context, "textured face requires UV coordinates");
                    }
                    uv[corner] = {value->x, value->y};
                }
                if (source.projection && matchesProjection(result, projections.at(*source.projection), corners, uv, mesh, source, loop)) {
                    face.textureMappingIndex = projections.at(*source.projection);
                } else {
                    pending.push_back({result.faces.size(), uv, context});
                }
            }
            result.faces.push_back(face);
        }
    }
}

}

ModelCompiler::ModelCompiler(const assets::image::TextureStore& textures) : textures_(&textures) {}

Model ModelCompiler::compile(const ModelDocument& document) const {
    try {
        document.validate();
    } catch (const std::invalid_argument& error) {
        fail(Kind::Scene, "Invalid model document", error.what());
    }
    if (!document.animations.empty() || document.skeletons.size() > 1) {
        fail(Kind::Skin, "Model", "native model records only encode discrete deformation groups");
    }
    Model result;
    std::vector<PendingMapping> pending;
    const auto transforms = document.worldTransforms();
    std::set<ModelElementId> referenced;
    for (const auto& [id, node] : document.nodes) {
        if (node.mesh) {
            referenced.insert(*node.mesh);
            compileMesh(document, *node.mesh, transforms.at(id), textures_, result, pending);
        }
    }
    for (const auto& [id, mesh] : document.meshes) {
        if (!referenced.contains(id)) {
            compileMesh(document, id, math::Mat4::identity(), textures_, result, pending);
        }
    }
    resolveMappings(result, pending);
    try {
        assets::model::ModelEncoder{}.encode(result);
    } catch (const std::invalid_argument& error) {
        fail(Kind::NativeLimit, "Model", error.what());
    }
    return result;
}

}
