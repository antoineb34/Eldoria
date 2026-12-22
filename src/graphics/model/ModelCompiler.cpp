#include "../../diagnostics/Profile.h"

#include "model/ModelCompiler.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <map>
#include <stdexcept>
#include <string>
#include <tuple>
#include <utility>

#include "model/ModelAttributes.h"
#include "model/ModelEncoder.h"

namespace eld::graphics {
namespace {

using Kind = ModelCompileErrorKind;
using Native = assets::model::Model;
using assets::model::Face;
using assets::model::Vertex;
using Point = std::array<double, 3>;
using Color = std::array<double, 4>;
using Basis = std::array<std::uint32_t, 3>;

constexpr auto NativeCount = std::numeric_limits<std::uint16_t>::max();
constexpr auto MappingCount = std::numeric_limits<std::uint8_t>::max();
constexpr std::size_t AddressableMappings = 64;
constexpr double PositionTolerance = 0.0001;
constexpr double UvTolerance = 0.00001;

[[noreturn]] void fail(Kind type, const std::string& context, const std::string& message) {
    throw ModelCompileError(type, context + ": " + message);
}

Vertex nativeVertex(Point point, std::optional<std::uint8_t> skin,
                    Kind kind, const std::string& context, bool quantize = false) {
    // ModelBuilder maps native (x, y, z) to (x, -y, z). Its inverse is the same reflection.
    point[1] = -point[1];
    std::array<float, 3> native{};
    for (std::size_t axis = 0; axis < point.size(); ++axis) {
        const double rounded = std::round(point[axis]);
        if (!std::isfinite(point[axis]) || std::abs(rounded) >= 536870912.0 ||
            (!quantize && std::abs(rounded - point[axis]) > PositionTolerance) ||
            static_cast<double>(static_cast<float>(rounded)) != rounded) {
            if (kind == Kind::Texture && !quantize && std::isfinite(point[axis]) &&
                std::abs(rounded - point[axis]) > PositionTolerance && std::abs(rounded) < 536870912.0) {
                fail(kind, context, "UV basis needs fractional vertices. Adjust the UVs or set a UV error tolerance for rounding");
            }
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
        saturation = delta / (light <= 0.5 ? high + low : (1.0 - high) + (1.0 - low));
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
    model::Id faceId;
    FaceUv uv;
    std::string context;
};

// 317 clamps U and repeats V. A perfect encoding can still smear an
// authored image at an edge, so report sampling separately from UV error.
void checkU(ModelConversionReport& report, model::Id faceId, const FaceUv& actual) {
    if (std::ranges::any_of(actual, [](const UV& uv) {
            return uv[0] < -UvTolerance || uv[0] > 1 + UvTolerance;
        })) {
        if (!report.uClampedTriangles) report.firstUClampedFace = faceId;
        ++report.uClampedTriangles;
    }
}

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
        fail(Kind::Texture, context, "texture coordinates define a singular basis. Project or unwrap the selected faces");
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

Basis basisVertices(Native& model, const Basis& corners, const PendingMapping& pending,
                    std::map<VertexKey, std::uint32_t>& vertices,
                    double maxUvError) {
    const std::array positions{
        point(model.vertices[corners[0]]), point(model.vertices[corners[1]]), point(model.vertices[corners[2]])
    };
    const auto basis = inverseUv(positions, pending.uv, pending.context);
    const auto skin = model.vertices[corners[0]].skin;
    const bool uniform = std::ranges::all_of(corners, [&](auto index) { return model.vertices[index].skin == skin; });
    Basis indices{};
    for (std::size_t axis = 0; axis < basis.size(); ++axis) {
        const auto vertex = nativeVertex(basis[axis], skin, Kind::Texture,
                                         pending.context, maxUvError > UvTolerance);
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

void resolveMappings(Native& model,
                     const std::vector<PendingMapping>& pending,
                     double maxUvError,
                     ModelConversionReport& report) {
    if (pending.empty()) {
        return;
    }
    std::map<VertexKey, std::uint32_t> vertices;
    for (std::size_t index = 0; index < model.vertices.size(); ++index) {
        vertices.try_emplace(vertexKey(model.vertices[index]), static_cast<std::uint32_t>(index));
    }
    std::map<Basis, std::uint32_t> mappings;
    for (std::size_t index = 0; index < model.textureMappings.size(); ++index) {
        const auto& mapping = model.textureMappings[index];
        mappings.try_emplace({mapping.originVertex, mapping.uVertex, mapping.vVertex}, index);
    }
    for (const auto& entry : pending) {
        auto& face = model.faces[entry.face];
        const Basis corners{face.a, face.b, face.c};
        const auto indices = basisVertices(model, corners, entry, vertices, maxUvError);
        const auto origin = toGraphicsPosition(model.vertices[indices[0]]);
        const auto u = toGraphicsPosition(model.vertices[indices[1]]);
        const auto v = toGraphicsPosition(model.vertices[indices[2]]);
        if (!nondegenerate(model.vertices[indices[0]], model.vertices[indices[1]], model.vertices[indices[2]])) {
            fail(Kind::Texture, entry.context, "native texture basis collapses");
        }
        FaceUv actual{};
        for (std::size_t corner = 0; corner < corners.size(); ++corner) {
            const auto projected = projectUv(toGraphicsPosition(model.vertices[corners[corner]]), origin, u, v);
            actual[corner] = {projected.x, projected.y};
            const double error = std::max(
                std::abs(double(projected.x) - entry.uv[corner][0]),
                std::abs(double(projected.y) - entry.uv[corner][1]));

            report.maxUvError =
                std::max(report.maxUvError, error);

            if (!std::isfinite(projected.x) ||
                !std::isfinite(projected.y) ||
                error > maxUvError) {
                fail(Kind::Texture, entry.context,
                     "UV projection error " + std::to_string(error) +
                     " exceeds tolerance " + std::to_string(maxUvError));
            }
        }
        checkU(report, entry.faceId, actual);
        const auto [found, inserted] = mappings.try_emplace(indices, static_cast<std::uint32_t>(model.textureMappings.size()));
        if (inserted) {
            if (model.textureMappings.size() >= MappingCount) {
                fail(Kind::NativeLimit, entry.context, "native texture mapping table exceeds 255 entries");
            }
            model.textureMappings.push_back({indices[0], indices[1], indices[2]});
        }
        face.textureMappingIndex = found->second;
    }
}

// The native table may retain 255 projections, but faces have six index bits.
// A UV edit can leave its old projection unused. Move only inaccessible active
// entries into vacant slots, preserving the other records and their indices.
void fitMappingIndices(Native& model) {
    const auto count = model.textureMappings.size();
    if (count <= AddressableMappings) return;
    if (count > MappingCount)
        fail(Kind::NativeLimit, "Model document", "native texture mapping table exceeds 255 entries");

    std::array<bool, AddressableMappings> reserved{};
    for (const auto& face : model.faces) {
        if (const auto index = face.textureMappingIndex; index && *index < AddressableMappings)
            reserved[*index] = true;
    }
    std::vector<std::optional<std::uint32_t>> remapped(count);
    std::uint32_t next = 0;
    for (auto& face : model.faces) {
        auto& index = face.textureMappingIndex;
        if (!index || *index < AddressableMappings) continue;
        auto& slot = remapped.at(*index);
        if (!slot) {
            while (next < AddressableMappings && reserved[next]) ++next;
            if (next == AddressableMappings)
                fail(Kind::NativeLimit, "Model document", "more than 64 active texture mappings. Reuse a UV basis or split the model");
            slot = next++;
            std::swap(model.textureMappings[*slot], model.textureMappings[*index]);
        }
        index = *slot;
    }
}

template<class T>
std::unordered_map<model::Id, const T*> byId(const std::vector<T>& values) {
    std::unordered_map<model::Id, const T*> ids;
    ids.reserve(values.size());
    for (const auto& value : values) {
        ids.emplace(value.id, &value);
    }
    return ids;
}

double determinant(const math::Mat4& transform) {
    const auto& m = transform.m;
    return double(m[0][0]) * (double(m[1][1]) * m[2][2] - double(m[1][2]) * m[2][1]) -
           double(m[0][1]) * (double(m[1][0]) * m[2][2] - double(m[1][2]) * m[2][0]) +
           double(m[0][2]) * (double(m[1][0]) * m[2][1] - double(m[1][1]) * m[2][0]);
}

Point transformed(const math::Mat4& matrix, const math::Vec3& position) {
    Point result{};
    for (std::size_t row = 0; row < result.size(); ++row) {
        result[row] = matrix.m[3][row] + double(matrix.m[0][row]) * position.x +
                      double(matrix.m[1][row]) * position.y + double(matrix.m[2][row]) * position.z;
    }
    return result;
}

bool near(math::Vec2 actual, UV expected) {
    return std::abs(actual.x - expected[0]) <= UvTolerance && std::abs(actual.y - expected[1]) <= UvTolerance;
}

using WorldMatrices = std::unordered_map<model::Id, math::Mat4>;

std::unordered_map<model::Id, std::uint8_t> nativeGroups(
    const model::Skin& skin, const model::Skeleton& skeleton, const model::Mesh& mesh,
    const WorldMatrices& world, const math::Mat4& meshWorld, const std::string& context
) {
    const auto joints = byId(skeleton.joints);
    struct Group {
        std::uint8_t id;
        double weight;
    };
    std::unordered_map<model::Id, Group> groups;
    for (const auto& influence : skin.weights) {
        if (influence.weight == 0) {
            continue;
        }
        const auto joint = joints.at(influence.joint);
        const auto index = joint - skeleton.joints.data();
        if (index > 255) {
            fail(Kind::Skin, context, "joint index exceeds native group range");
        }
        auto [group, inserted] = groups.try_emplace(influence.vertex, Group{static_cast<std::uint8_t>(index), 0});
        if (!inserted && group->second.id != index) {
            fail(Kind::Skin, context, "native skin requires exactly one joint per vertex");
        }
        group->second.weight += influence.weight;
    }
    std::unordered_map<model::Id, std::uint8_t> result;
    std::array<bool, 256> checked{};
    for (const auto& vertex : mesh.vertices) {
        const auto group = groups.find(vertex.id);
        if (vertex.nativeGroup || group == groups.end() || std::abs(group->second.weight - 1.0) > 8 * std::numeric_limits<double>::epsilon()) {
            fail(Kind::Skin, context, "native skin requires an unambiguous full weight for every vertex");
        }
        const auto index = group->second.id;
        if (!checked[index]) {
            const auto& joint = skeleton.joints[index];
            const auto bound = joint.inverseBind * world.at(joint.node);
            for (std::size_t row = 0; row < 4; ++row) {
                for (std::size_t column = 0; column < 4; ++column) {
                    if (!std::isfinite(bound.m[row][column]) ||
                        std::abs(bound.m[row][column] - meshWorld.m[row][column]) > PositionTolerance) {
                        fail(Kind::Skin, context, "skin bind pose differs from the mesh transform");
                    }
                }
            }
            checked[index] = true;
        }
        result.emplace(vertex.id, index);
    }
    return result;
}

struct Compilation {
    const ModelCompileOptions& options;
    std::unordered_map<model::Id, const model::Material*> materials;
    std::unordered_map<model::Id, const model::Texture*> textures;
    Native native;
    std::vector<PendingMapping> pending;
    ModelConversionReport report;

    std::optional<assets::image::TextureId> texture(const model::Material& material, bool preserved,
                                                    const std::string& context) const {
        if (!material.baseColorTexture) {
            if (material.opacityMode == model::OpacityMode::Mask) {
                fail(Kind::Material, context, "native masks require a texture");
            }
            return std::nullopt;
        }
        const auto id = *material.baseColorTexture;
        const auto* source = textures.at(id);
        if (source->sampling != model::TextureSampling{} &&
            !options.normalizeTextureSampling) {
            fail(Kind::Texture, context, "sampler differs from native nearest, clamp-U and repeat-V");
        }
        if (const auto binding = options.textures.find(id); binding != options.textures.end()) {
            if (material.opacityMode == model::OpacityMode::Opaque && !binding->second.opaque) {
                fail(Kind::Material, context, "opaque material cannot ignore native texture cutouts");
            }
            return binding->second.id;
        }
        const auto* existing = std::get_if<assets::image::TextureId>(&source->source);
        if (!existing || !preserved) {
            fail(Kind::Texture, context, "texture requires a resolved native target");
        }
        return *existing;
    }

    void addFace(const model::Face& face, const std::array<std::size_t, 3>& triangle,
                 const std::unordered_map<model::Id, std::uint32_t>& vertices,
                 const std::unordered_map<model::Id, std::uint32_t>& projections) {
        const std::string context = "Face " + std::to_string(face.id);
        const model::Material neutral{.id = 0};
        const auto& material = face.material ? *materials.at(*face.material) : neutral;
        const bool preserved = face.nativePriority.has_value();
        if (material.normalTexture || material.doubleSided || material.shading == model::Shading::Unlit ||
            face.shading == model::Shading::Unlit ||
            material.emissive.x != 0 || material.emissive.y != 0 || material.emissive.z != 0 ||
            (material.metallic != 0 && material.metallic != 1) ||
            (material.roughness != 1 && !(material.metallic == 0 && material.roughness == 0.5))) {
            fail(Kind::Material, context, "material requires unsupported lighting, maps or sidedness");
        }
        if (!options.dropNonNativeAttributes && (material.metallic != 0 || material.roughness != 1)) {
            fail(Kind::Material, context, "native compilation requires permission to drop metallic or roughness factors");
        }
        const auto nativeTexture = texture(material, preserved, context);

        if (material.baseColorTexture &&
            textures.at(*material.baseColorTexture)->sampling !=
                model::TextureSampling{}) {
            ++report.normalizedSamplerFaces;
        }
        if (material.opacityMode == model::OpacityMode::Mask && (material.alphaCutoff != 0.5 || material.opacity != 1)) {
            fail(Kind::Material, context, "native texture masks require the default cutoff and full opacity");
        }

        Basis corners{};
        FaceUv uv{};
        unsigned uvCount = 0;
        Color color{};
        for (std::size_t i = 0; i < triangle.size(); ++i) {
            const auto& source = face.corners[triangle[i]];
            if (!options.dropNonNativeAttributes && (source.normal || (source.uv && !nativeTexture))) {
                fail(Kind::Accessor, context, "native compilation requires permission to drop corner normals or unused UVs");
            }
            corners[i] = vertices.at(source.vertex);
            const auto tint = source.color.value_or(math::Vec4{1, 1, 1, 1});
            const Color tinted{double(material.color.x) * tint.x, double(material.color.y) * tint.y,
                double(material.color.z) * tint.z,
                material.opacityMode == model::OpacityMode::Opaque ? 1.0 : material.opacity * tint.w};
            if (i > 0 && color != tinted) {
                fail(Kind::Material, context, "native faces cannot interpolate corner colour or alpha");
            }
            color = tinted;
            if (source.uv) {
                uv[i] = {source.uv->x, source.uv->y};
                ++uvCount;
            }
        }
        if (!preserved && !nondegenerate(native.vertices[corners[0]], native.vertices[corners[1]], native.vertices[corners[2]])) {
            fail(Kind::Primitive, context, "native triangle is degenerate");
        }

        Face result{.a = corners[0], .b = corners[1], .c = corners[2],
            .priority = face.nativePriority.value_or(0), .skin = face.nativeGroup,
            .textureId = nativeTexture, .textureMappingIndex = std::nullopt};
        if (face.shading == model::Shading::Flat || material.shading == model::Shading::Flat) {
            result.renderType = 1;
        }
        const auto alpha = std::lround((1 - color[3]) * 255.0);
        if (!options.quantizeAlpha && std::abs(1 - color[3] - double(alpha) / 255.0) > 0.000001) {
            fail(Kind::Material, context, "opacity is not exactly representable in native alpha");
        }
        result.alpha = static_cast<std::uint8_t>(alpha);

        if (nativeTexture) {
            if (color[0] != 1 || color[1] != 1 || color[2] != 1 ||
                (material.opacityMode == model::OpacityMode::Mask && result.alpha != 0)) {
                fail(Kind::Material, context, "native textured faces cannot represent RGB tint or modulated cutouts");
            }
            result.color = *nativeTexture;
            const bool hasUv = uvCount == corners.size();
            if (uvCount && !hasUv) {
                fail(Kind::Texture, context, "incomplete UVs. Project or unwrap the selected faces before compiling");
            }
            if (face.textureProjection) {
                const auto index = projections.at(*face.textureProjection);
                const auto& recorded = native.textureMappings[index];
                const auto origin = toGraphicsPosition(native.vertices[recorded.originVertex]);
                const auto u = toGraphicsPosition(native.vertices[recorded.uVertex]);
                const auto v = toGraphicsPosition(native.vertices[recorded.vVertex]);
                bool same = true;
                FaceUv actual{};
                for (std::size_t corner = 0; corner < corners.size(); ++corner) {
                    const auto p = projectUv(toGraphicsPosition(native.vertices[corners[corner]]), origin, u, v);
                    actual[corner] = {p.x, p.y};
                    if (hasUv) same &= near(p, uv[corner]);
                }
                if (same) {
                    checkU(report, face.id, actual);
                    result.textureMappingIndex = index;
                }
            }
            if (!result.textureMappingIndex) {
                if (!hasUv) {
                    fail(Kind::Texture, context, "native textured face requires complete UV coordinates or a projection");
                }
                pending.push_back({native.faces.size(), face.id, uv, context});
            }
        } else {
            if (face.textureProjection) {
                fail(Kind::Texture, context, "texture projection requires a material texture");
            }
            const auto matches = [&](std::uint16_t packed) {
                const auto rgba = expandNativeColor(packed, 0);
                return std::abs(rgba.x - color[0]) <= 0.000001 && std::abs(rgba.y - color[1]) <= 0.000001 &&
                       std::abs(rgba.z - color[2]) <= 0.000001;
            };
            if (material.nativeColor && matches(*material.nativeColor)) {
                result.color = *material.nativeColor;
            } else {
                result.color = nativeColor(color);
                if (!options.quantizeColor && !matches(result.color)) {
                    fail(Kind::Material, context, "RGB requires explicit native colour quantization");
                }
            }
            const auto rgb = expandNativeColor(result.color, 0);
            const auto error = 255.0 * std::max({std::abs(color[0] - rgb.x), std::abs(color[1] - rgb.y),
                                                 std::abs(color[2] - rgb.z)});
            if (error > report.maxColorErrorRgb8) {
                report.maxColorErrorRgb8 = error;
                report.worstColorFace = face.id;
            }
        }
        native.faces.push_back(result);
    }

    void addMesh(const model::Mesh& mesh, const math::Mat4& transform,
                 const std::unordered_map<model::Id, std::uint8_t>& groups) {
        if (!options.dropNonNativeAttributes && std::ranges::any_of(mesh.edges, [](const auto& edge) {
            return edge.sharp || edge.seam;
        })) {
            fail(Kind::Primitive, mesh.name, "native compilation requires permission to drop edge annotations");
        }
        const auto orientation = determinant(transform);
        if (!std::isfinite(orientation) || orientation == 0) {
            fail(Kind::Coordinate, mesh.name, "node transform is singular or nonfinite");
        }
        if (native.vertices.size() + mesh.vertices.size() > NativeCount) {
            fail(Kind::NativeLimit, mesh.name, "too many native vertices");
        }
        std::unordered_map<model::Id, std::uint32_t> vertices;
        for (const auto& vertex : mesh.vertices) {
            vertices.emplace(vertex.id, native.vertices.size());
            const auto group = groups.find(vertex.id);
            const auto skin = group == groups.end() ? vertex.nativeGroup : std::optional{group->second};
            const auto source = transformed(transform, vertex.position);
            const auto stored = nativeVertex(source, skin,
                Kind::Coordinate, mesh.name, options.quantizePositions);

            const auto actual = point(stored);

            report.maxPositionError = std::max(
                report.maxPositionError,
                std::hypot(source[0] - actual[0],
                           source[1] - actual[1],
                           source[2] - actual[2]));

            native.vertices.push_back(stored);
        }
        std::unordered_map<model::Id, std::uint32_t> projections;
        for (const auto& projection : mesh.projections) {
            projections.emplace(projection.id, native.textureMappings.size());
            native.textureMappings.push_back({vertices.at(projection.vertices[0]),
                vertices.at(projection.vertices[1]), vertices.at(projection.vertices[2])});
        }
        for (const auto& face : mesh.faces) {
            for (auto triangle : triangulate(mesh, face)) {
                if (orientation < 0) {
                    std::swap(triangle[1], triangle[2]);
                }
                addFace(face, triangle, vertices, projections);
            }
        }
    }
};

}

std::uint16_t quantizeNativeColor(const math::Vec3& rgb) {
    if (!(rgb.x >= 0 && rgb.x <= 1 && rgb.y >= 0 && rgb.y <= 1 &&
          rgb.z >= 0 && rgb.z <= 1)) {
        throw std::invalid_argument("Native colors require RGB components in [0,1]");
    }
    return nativeColor({rgb.x,rgb.y,rgb.z,1.0});
}

assets::model::Model ModelCompiler::compile(
    const ModelDocument& document,
    const ModelCompileOptions& options) const {
    return compileWithReport(document, options).model;
}

ModelCompilation ModelCompiler::compileWithReport(
    const ModelDocument& document,
    const ModelCompileOptions& options) const {
    const eld::diagnostics::Scope timing(eld::diagnostics::Stage::ModelCompile);
    document.validate();
    if (!document.animations.empty()) {
        fail(Kind::Scene, "Model document", "animation clips cannot be encoded in a native model");
    }
    const auto meshes = byId(document.meshes);
    const auto skins = byId(document.skins);
    const auto skeletons = byId(document.skeletons);
    const auto world = worldTransforms(document);
    Compilation compilation{options, byId(document.materials), byId(document.textures), {}, {}};

    std::optional<model::Id> rig;
    for (const auto& node : document.nodes) {
        if (!node.mesh) {
            continue;
        }
        const auto& mesh = *meshes.at(*node.mesh);
        const auto& transform = world.at(node.id);
        std::unordered_map<model::Id, std::uint8_t> groups;
        if (node.skin) {
            const auto& skin = *skins.at(*node.skin);
            if (rig && *rig != skin.skeleton) {
                fail(Kind::Skin, node.name, "native models require one shared joint table");
            }
            rig = skin.skeleton;
            groups = nativeGroups(skin, *skeletons.at(skin.skeleton), mesh, world, transform, node.name);
        }
        compilation.addMesh(mesh, transform, groups);
    }
    if (!std::isfinite(options.maxUvError) ||
        options.maxUvError < UvTolerance ||
        options.maxUvError > 1.0) {
        fail(Kind::Texture, "Model document", "Invalid UV error tolerance");
    }

    resolveMappings(compilation.native, compilation.pending,
                    options.maxUvError, compilation.report);
    fitMappingIndices(compilation.native);
    try {
        assets::model::ModelEncoder{}.encode(compilation.native);
    } catch (const std::invalid_argument& error) {
        fail(Kind::NativeLimit, "Model document", error.what());
    } catch (const std::length_error& error) {
        fail(Kind::NativeLimit, "Model document", error.what());
    }
    compilation.report.vertices = compilation.native.vertices.size();
    compilation.report.faces = compilation.native.faces.size();
    compilation.report.textureMappings =
        compilation.native.textureMappings.size();

    return {std::move(compilation.native), compilation.report};
}

}
