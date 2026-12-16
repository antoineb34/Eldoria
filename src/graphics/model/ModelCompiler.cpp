#include "ModelCompiler.h"
#include "ModelCoordinates.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <map>
#include <memory>
#include <numeric>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include <cgltf.h>
#include <yyjson.h>

#include "image/texture/TextureStore.h"

namespace eld::graphics {
namespace {

using Kind = ModelCompileErrorKind;
using eld::model::Face;
using eld::model::NativeModel;
using eld::model::Vertex;
using Point = std::array<double, 3>;
using Color = std::array<double, 4>;
using Basis = std::array<std::uint32_t, 3>;
using Matrix = std::array<double, 16>;

constexpr std::size_t NativeCount = std::numeric_limits<std::uint16_t>::max();
constexpr double PositionTolerance = 0.0001;
constexpr double UvTolerance = 0.00001;
constexpr Matrix Identity{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};

[[noreturn]] void fail(Kind type, const std::string& context, const std::string& message) {
    throw ModelCompileError(type, context + ": " + message);
}

Matrix multiply(const Matrix& a, const Matrix& b) {
    Matrix result{};
    for (std::size_t column = 0; column < 4; ++column) {
        for (std::size_t row = 0; row < 4; ++row) {
            for (std::size_t k = 0; k < 4; ++k) {
                result[column * 4 + row] += a[k * 4 + row] * b[column * 4 + k];
            }
        }
    }
    return result;
}

Matrix local(const cgltf_node& node, const std::string& context) {
    if (node.has_matrix && (node.has_translation || node.has_rotation || node.has_scale)) {
        fail(Kind::Scene, context, "matrix and TRS are mutually exclusive");
    }
    if (node.has_rotation) {
        const double norm = std::inner_product(node.rotation, node.rotation + 4, node.rotation, 0.0);
        if (!std::isfinite(norm) || std::abs(norm - 1.0) > PositionTolerance) {
            fail(Kind::Coordinate, context, "node quaternion is not a finite unit rotation");
        }
    }

    std::array<float, 16> values{};
    cgltf_node_transform_local(&node, values.data());
    Matrix result;
    std::ranges::copy(values, result.begin());
    if (!std::ranges::all_of(result, [](double value) { return std::isfinite(value); }) ||
        result[3] != 0 || result[7] != 0 || result[11] != 0 || result[15] != 1) {
        fail(Kind::Coordinate, context, "node transform must be finite and affine");
    }
    return result;
}

Matrix world(const cgltf_node& node, const std::string& context) {
    auto result = local(node, context);
    for (auto* parent = node.parent; parent; parent = parent->parent) {
        result = multiply(local(*parent, context), result);
    }
    return result;
}

double determinant(const Matrix& m) {
    return m[0] * (m[5] * m[10] - m[9] * m[6]) -
           m[4] * (m[1] * m[10] - m[9] * m[2]) +
           m[8] * (m[1] * m[6] - m[5] * m[2]);
}

Point transformed(const Matrix& matrix, const std::array<float, 3>& point) {
    Point result{};
    for (std::size_t row = 0; row < 3; ++row) {
        result[row] = matrix[12 + row];
        for (std::size_t column = 0; column < 3; ++column) {
            result[row] += matrix[column * 4 + row] * point[column];
        }
    }
    return result;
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

bool present(const cgltf_accessor* accessor, cgltf_type shape) {
    return accessor && accessor->type == shape && accessor->buffer_view && !accessor->is_sparse;
}

bool floats(const cgltf_accessor* accessor, cgltf_type shape) {
    return present(accessor, shape) && accessor->component_type == cgltf_component_type_r_32f;
}

bool unitValues(const cgltf_accessor* accessor, cgltf_type shape) {
    return present(accessor, shape) && (accessor->component_type == cgltf_component_type_r_32f ||
        (accessor->normalized && (accessor->component_type == cgltf_component_type_r_8u ||
                                  accessor->component_type == cgltf_component_type_r_16u)));
}

template<std::size_t Count>
std::array<float, Count> readFloats(const cgltf_accessor& accessor, std::size_t index,
                                   Kind kind, const std::string& context) {
    std::array<float, Count> values{};
    if (!cgltf_accessor_read_float(&accessor, index, values.data(), values.size()) ||
        !std::ranges::all_of(values, [](float value) { return std::isfinite(value); })) {
        fail(kind, context, "accessor contains a nonfinite or unreadable value");
    }
    return values;
}

bool inUnitRange(double value) {
    return std::isfinite(value) && value >= 0.0 && value <= 1.0;
}

struct Material {
    Color rgba{1.0, 1.0, 1.0, 1.0};
    cgltf_alpha_mode alpha = cgltf_alpha_mode_opaque;
    std::optional<std::uint16_t> texture;
    bool solidTexture = true;
};

std::uint16_t textureId(const cgltf_material& material, const std::string& context) {
    using Json = std::unique_ptr<yyjson_doc, decltype(&yyjson_doc_free)>;
    const std::string_view extras = material.extras.data ? material.extras.data : "";
    const Json doc(yyjson_read(extras.data(), extras.size(), 0), &yyjson_doc_free);
    if (!doc || !yyjson_is_obj(yyjson_doc_get_root(doc.get()))) {
        fail(Kind::Texture, context, "base-colour texture requires material.extras.eldoriaTextureId");
    }
    auto* root = yyjson_doc_get_root(doc.get());
    std::optional<std::uint16_t> result;
    std::size_t index, count;
    yyjson_val *key, *value;
    yyjson_obj_foreach(root, index, count, key, value) {
        if (yyjson_equals_str(key, "eldoriaTextureId")) {
            if (result || !yyjson_is_uint(value) || yyjson_get_uint(value) > NativeCount) {
                fail(Kind::Texture, context, "eldoriaTextureId must be one native unsigned 16-bit ID");
            }
            result = static_cast<std::uint16_t>(yyjson_get_uint(value));
        }
    }
    if (!result) {
        fail(Kind::Texture, context, "base-colour texture requires material.extras.eldoriaTextureId");
    }
    return *result;
}

Material readMaterial(const cgltf_material* source, const eld::assets::image::TextureStore* textures,
                      const std::string& context) {
    if (!source) {
        return {};
    }
    const auto& pbr = source->pbr_metallic_roughness;
    const bool neutralPbr = (pbr.metallic_factor == 0 || pbr.metallic_factor == 1) &&
        (pbr.roughness_factor == 1 || (pbr.metallic_factor == 0 && pbr.roughness_factor == 0.5f));
    if (source->extensions_count || source->unlit || source->double_sided ||
        source->normal_texture.texture || source->occlusion_texture.texture ||
        source->emissive_texture.texture || pbr.metallic_roughness_texture.texture ||
        std::ranges::any_of(source->emissive_factor, [](float value) { return value != 0; }) ||
        (source->has_pbr_metallic_roughness && !neutralPbr)) {
        fail(Kind::Material, context, "material has unsupported PBR, lighting or sidedness");
    }

    Material result;
    std::ranges::copy(pbr.base_color_factor, result.rgba.begin());
    if (!std::ranges::all_of(result.rgba, inUnitRange)) {
        fail(Kind::Material, context, "base colour factor is outside [0, 1]");
    }
    result.alpha = source->alpha_mode;
    const auto& base = pbr.base_color_texture;
    if (result.alpha == cgltf_alpha_mode_mask &&
        (!base.texture || source->alpha_cutoff != 0.5f || result.rgba[3] != 1.0)) {
        fail(Kind::Material, context, "native masks require a texture and the default cutoff and opacity");
    }
    if (base.texture) {
        if (base.texcoord != 0 || base.has_transform || !base.texture->image || base.texture->extensions_count) {
            fail(Kind::Texture, context, "base colour must use a regular TEXCOORD_0 texture");
        }
        const auto* sampler = base.texture->sampler;
        if (sampler && (sampler->wrap_s != cgltf_wrap_mode_clamp_to_edge ||
                        sampler->wrap_t != cgltf_wrap_mode_repeat ||
                        (sampler->mag_filter != cgltf_filter_type_undefined && sampler->mag_filter != cgltf_filter_type_nearest) ||
                        (sampler->min_filter != cgltf_filter_type_undefined && sampler->min_filter != cgltf_filter_type_nearest))) {
            fail(Kind::Texture, context, "sampler differs from native nearest, clamp-U and repeat-V");
        }
        result.texture = textureId(*source, context);
        if (!textures || !textures->contains(*result.texture)) {
            fail(Kind::Texture, context, "referenced native texture is unavailable");
        }
        try {
            const auto& pixels = textures->get(*result.texture).pixels;
            if (pixels.empty()) {
                fail(Kind::Texture, context, "referenced native texture is empty");
            }
            result.solidTexture = std::ranges::all_of(pixels, [](const auto& pixel) { return pixel.alpha == 255; });
        } catch (const std::exception& error) {
            fail(Kind::Texture, context, error.what());
        }
        if (result.alpha == cgltf_alpha_mode_opaque && !result.solidTexture) {
            fail(Kind::Material, context, "opaque alpha mode cannot ignore native texture cutouts");
        }
    }
    return result;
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

struct Attributes {
    const cgltf_accessor* position = nullptr;
    const cgltf_accessor* uv = nullptr;
    const cgltf_accessor* color = nullptr;
    const cgltf_accessor* joints = nullptr;
    const cgltf_accessor* weights = nullptr;
};

Attributes attributes(const cgltf_primitive& primitive, const cgltf_skin* skin,
                      const std::string& context) {
    Attributes result;
    for (std::size_t index = 0; index < primitive.attributes_count; ++index) {
        const auto& attribute = primitive.attributes[index];
        const cgltf_accessor** target = nullptr;
        switch (attribute.type) {
            case cgltf_attribute_type_position: target = &result.position; break;
            case cgltf_attribute_type_texcoord: target = &result.uv; break;
            case cgltf_attribute_type_color: target = &result.color; break;
            case cgltf_attribute_type_joints: target = &result.joints; break;
            case cgltf_attribute_type_weights: target = &result.weights; break;
            case cgltf_attribute_type_normal:
            case cgltf_attribute_type_tangent:
                // The runtime derives normals from native geometry. Tangent-space maps are unsupported.
                continue;
            default:
                fail(Kind::Accessor, context, "unsupported vertex attribute");
        }
        if (*target || attribute.index != 0) {
            fail(Kind::Accessor, context, "duplicate attribute or unsupported attribute set");
        }
        *target = attribute.data;
    }

    if (!floats(result.position, cgltf_type_vec3)) {
        fail(Kind::Accessor, context, "POSITION requires dense FLOAT VEC3 data");
    }
    if (result.uv && !unitValues(result.uv, cgltf_type_vec2)) {
        fail(Kind::Accessor, context, "TEXCOORD_0 requires dense VEC2 float or normalized unsigned data");
    }
    if (result.color && !unitValues(result.color, cgltf_type_vec3) && !unitValues(result.color, cgltf_type_vec4)) {
        fail(Kind::Accessor, context, "COLOR_0 requires dense VEC3 or VEC4 colour data");
    }
    if (skin) {
        if (!present(result.joints, cgltf_type_vec4) || result.joints->normalized ||
            (result.joints->component_type != cgltf_component_type_r_8u &&
             result.joints->component_type != cgltf_component_type_r_16u) ||
            !unitValues(result.weights, cgltf_type_vec4) || skin->joints_count == 0) {
            fail(Kind::Skin, context, "skinning requires JOINTS_0, WEIGHTS_0 and a nonempty joint table");
        }
    } else if (result.joints || result.weights) {
        fail(Kind::Skin, context, "joint attributes require a skin");
    }
    return result;
}

std::uint8_t jointGroup(const Attributes& attributes, const cgltf_skin& skin, std::size_t index,
                        const Matrix& meshWorld, std::vector<bool>& bound, const std::string& context) {
    std::array<cgltf_uint, 4> joints{};
    if (!cgltf_accessor_read_uint(attributes.joints, index, joints.data(), joints.size())) {
        fail(Kind::Skin, context, "could not read joint influences");
    }
    const auto& weightAccessor = *attributes.weights;
    std::array<double, 4> weights{};
    double fullWeight = 1.0;
    if (weightAccessor.component_type == cgltf_component_type_r_32f) {
        std::ranges::copy(readFloats<4>(weightAccessor, index, Kind::Skin, context), weights.begin());
    } else {
        std::array<cgltf_uint, 4> normalized{};
        if (!cgltf_accessor_read_uint(&weightAccessor, index, normalized.data(), normalized.size())) {
            fail(Kind::Skin, context, "could not read normalized joint weights");
        }
        std::ranges::copy(normalized, weights.begin());
        fullWeight = weightAccessor.component_type == cgltf_component_type_r_8u ? 255.0 : 65535.0;
    }
    std::optional<cgltf_uint> group;
    double weightSum = 0.0;
    for (std::size_t influence = 0; influence < weights.size(); ++influence) {
        if (joints[influence] >= skin.joints_count) {
            fail(Kind::Skin, context, "joint influence references an invalid joint");
        }
        if (weights[influence] == 0.0) {
            continue;
        }
        const auto joint = joints[influence];
        if (weights[influence] < 0.0 || joint > 255 || (group && *group != joint)) {
            fail(Kind::Skin, context, "requires one full-weight joint in native group range 0–255");
        }
        group = joint;
        weightSum += weights[influence];
    }
    if (!group || weightSum != fullWeight) {
        fail(Kind::Skin, context, "effective native joint weight is not one");
    }

    if (!bound[*group]) {
        Matrix bind = Identity;
        if (skin.inverse_bind_matrices) {
            if (!floats(skin.inverse_bind_matrices, cgltf_type_mat4) ||
                skin.inverse_bind_matrices->count != skin.joints_count) {
                fail(Kind::Skin, context, "invalid inverse bind matrix accessor");
            }
            std::ranges::copy(readFloats<16>(*skin.inverse_bind_matrices, *group, Kind::Skin, context), bind.begin());
        }
        const auto pose = multiply(world(*skin.joints[*group], context), bind);
        for (std::size_t element = 0; element < pose.size(); ++element) {
            if (!std::isfinite(pose[element]) || std::abs(pose[element] - meshWorld[element]) > PositionTolerance) {
                fail(Kind::Skin, context, "skin bind pose differs from the mesh node transform");
            }
        }
        bound[*group] = true;
    }
    return static_cast<std::uint8_t>(*group);
}

Color colorAt(const Attributes& attributes, const Material& material, std::size_t index,
              const std::string& context) {
    if (!attributes.color) {
        return material.rgba;
    }
    auto source = readFloats<4>(*attributes.color, index, Kind::Material, context);
    if (attributes.color->type == cgltf_type_vec3) {
        source[3] = 1;
    }
    Color rgba = material.rgba;
    for (std::size_t component = 0; component < rgba.size(); ++component) {
        if (!inUnitRange(source[component])) {
            fail(Kind::Material, context, "vertex colour is outside [0, 1]");
        }
        rgba[component] *= source[component];
    }
    return rgba;
}

Color faceColor(const Attributes& attributes, const Material& material,
                const Basis& corners, const std::string& context) {
    auto color = colorAt(attributes, material, corners[0], context);
    auto second = colorAt(attributes, material, corners[1], context);
    auto third = colorAt(attributes, material, corners[2], context);
    if (material.alpha == cgltf_alpha_mode_opaque) {
        color[3] = second[3] = third[3] = 1.0;
    }
    if (color != second || color != third) {
        fail(Kind::Material, context, "native faces cannot represent interpolated vertex colour or alpha");
    }
    if (material.texture && (color[0] != 1.0 || color[1] != 1.0 || color[2] != 1.0 ||
                             (material.alpha == cgltf_alpha_mode_mask && color[3] != 1.0))) {
        fail(Kind::Material, context, "native textured faces cannot represent RGB tint or a modulated cutout");
    }
    return color;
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

Basis basisVertices(NativeModel& model, const Basis& corners, const PendingMapping& pending,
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

void resolveMappings(NativeModel& model, const std::vector<PendingMapping>& pending) {
    if (pending.empty()) {
        return;
    }
    std::map<VertexKey, std::uint32_t> vertices;
    for (std::size_t index = 0; index < model.vertices.size(); ++index) {
        vertices.try_emplace(vertexKey(model.vertices[index]), static_cast<std::uint32_t>(index));
    }
    std::map<Basis, std::uint32_t> mappings;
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
        const auto [found, inserted] = mappings.try_emplace(indices, static_cast<std::uint32_t>(mappings.size()));
        if (inserted) {
            if (model.textureMappings.size() == 64) {
                fail(Kind::NativeLimit, entry.context, "texture references exceed the six-bit mapping index");
            }
            model.textureMappings.push_back({indices[0], indices[1], indices[2]});
        }
        face.textureMappingIndex = found->second;
    }
}

bool signedSmart(std::int64_t delta) {
    return delta >= -16384 && delta <= 16383;
}

std::size_t smartLength(std::int64_t delta) {
    return delta >= -64 && delta <= 63 ? 1 : 2;
}

void validateNativeLimits(const NativeModel& model) {
    std::array<std::size_t, 3> coordinateBytes{};
    std::array<std::int64_t, 3> previous{};
    for (std::size_t index = 0; index < model.vertices.size(); ++index) {
        const auto& vertex = model.vertices[index];
        const std::array<std::int64_t, 3> current{
            static_cast<std::int64_t>(vertex.x), static_cast<std::int64_t>(vertex.y), static_cast<std::int64_t>(vertex.z)
        };
        for (std::size_t axis = 0; axis < current.size(); ++axis) {
            const auto delta = current[axis] - previous[axis];
            if (!signedSmart(delta)) {
                fail(Kind::NativeLimit, "Vertex " + std::to_string(index), "coordinate delta exceeds signed-smart range");
            }
            if (delta != 0) {
                coordinateBytes[axis] += smartLength(delta);
            }
            if (coordinateBytes[axis] > NativeCount) {
                fail(Kind::NativeLimit, "Vertex " + std::to_string(index), "coordinate stream exceeds its native footer width");
            }
        }
        previous = current;
    }

    std::size_t faceBytes = 0;
    Face prior;
    for (std::size_t index = 0; index < model.faces.size(); ++index) {
        const auto& face = model.faces[index];
        const auto delta = std::int64_t{face.c} - prior.c;
        const bool reuse = signedSmart(delta) &&
            ((face.a == prior.a && face.b == prior.c) || (face.a == prior.c && face.b == prior.b) ||
             (face.a == prior.b && face.b == prior.a));
        if (reuse) {
            faceBytes += smartLength(delta);
        } else {
            const std::array deltas{std::int64_t{face.a} - prior.c, std::int64_t{face.b} - face.a,
                                    std::int64_t{face.c} - face.b};
            for (const auto step : deltas) {
                if (!signedSmart(step)) {
                    fail(Kind::NativeLimit, "Face " + std::to_string(index), "index delta exceeds signed-smart range");
                }
                faceBytes += smartLength(step);
            }
        }
        if (faceBytes > NativeCount) {
            fail(Kind::NativeLimit, "Face " + std::to_string(index), "index stream exceeds its native footer width");
        }
        prior = face;
    }
}

struct Compilation {
    const cgltf_data& document;
    const eld::assets::image::TextureStore* textures;
    NativeModel model;
    std::vector<PendingMapping> mappings;

    std::size_t accessorId(const cgltf_accessor* accessor) const {
        return accessor ? static_cast<std::size_t>(accessor - document.accessors) + 1 : 0;
    }

    void addNode(const cgltf_node& node) {
        const auto nodeId = std::to_string(&node - document.nodes);
        const std::string context = "Node " + nodeId;
        if (!node.mesh || !node.mesh->primitives_count || node.weights_count || node.mesh->weights_count ||
            node.has_mesh_gpu_instancing || node.extensions_count) {
            fail(Kind::Primitive, context, "empty, morphed or extended meshes are unsupported");
        }
        const auto transform = world(node, context);
        const auto handedness = determinant(transform);
        if (!std::isfinite(handedness) || handedness == 0) {
            fail(Kind::Coordinate, context, "node transform is singular or nonfinite");
        }

        std::map<std::array<std::size_t, 3>, std::size_t> vertexRanges;
        std::vector<bool> bound(node.skin ? node.skin->joints_count : 0);
        for (std::size_t number = 0; number < node.mesh->primitives_count; ++number) {
            const auto& primitive = node.mesh->primitives[number];
            const auto label = context + " primitive " + std::to_string(number);
            if (primitive.type != cgltf_primitive_type_triangles || primitive.targets_count ||
                primitive.has_draco_mesh_compression || primitive.extensions_count || primitive.mappings_count) {
                fail(Kind::Primitive, label, "requires ordinary TRIANGLES without morph targets or extensions");
            }
            const auto attrs = attributes(primitive, node.skin, label);
            const auto material = readMaterial(primitive.material, textures, label);
            if (material.texture && !attrs.uv) {
                fail(Kind::Texture, label, "textured primitive is missing TEXCOORD_0");
            }
            const auto* indices = primitive.indices;
            if (indices && (!present(indices, cgltf_type_scalar) || indices->normalized ||
                (indices->component_type != cgltf_component_type_r_8u &&
                 indices->component_type != cgltf_component_type_r_16u &&
                 indices->component_type != cgltf_component_type_r_32u))) {
                fail(Kind::Index, label, "triangle indices must be dense unnormalized unsigned scalars");
            }
            const auto count = indices ? indices->count : attrs.position->count;
            if (count % 3 || count == 0) {
                fail(Kind::Index, label, "triangle index count must be a positive multiple of three");
            }
            if (count / 3 > NativeCount - model.faces.size()) {
                fail(Kind::NativeLimit, label, "too many native faces");
            }

            const std::array key{accessorId(attrs.position), accessorId(attrs.joints), accessorId(attrs.weights)};
            const auto [range, inserted] = vertexRanges.try_emplace(key, model.vertices.size());
            if (inserted) {
                if (attrs.position->count > NativeCount - model.vertices.size()) {
                    fail(Kind::NativeLimit, label, "too many native vertices");
                }
                for (std::size_t index = 0; index < attrs.position->count; ++index) {
                    const auto position = readFloats<3>(*attrs.position, index, Kind::Coordinate, label);
                    std::optional<std::uint8_t> group;
                    if (node.skin) {
                        group = jointGroup(attrs, *node.skin, index, transform, bound, label);
                    }
                    model.vertices.push_back(nativeVertex(transformed(transform, position), group, Kind::Coordinate, label));
                }
            }
            addFaces(primitive, attrs, material, label, range->second, count, handedness < 0);
        }
    }

    void addFaces(const cgltf_primitive& primitive, const Attributes& attrs, const Material& material,
                  const std::string& label, std::size_t offset, std::size_t count, bool reflected) {
        for (std::size_t index = 0; index < count; index += 3) {
            const auto context = label + " face " + std::to_string(index / 3);
            Basis localCorners{};
            for (std::size_t corner = 0; corner < 3; ++corner) {
                const auto value = primitive.indices
                    ? cgltf_accessor_read_index(primitive.indices, index + corner) : index + corner;
                if (value >= attrs.position->count) {
                    fail(Kind::Index, context, "index is outside POSITION");
                }
                localCorners[corner] = static_cast<std::uint32_t>(value);
            }
            if (reflected) {
                std::swap(localCorners[1], localCorners[2]);
            }
            const auto a = static_cast<std::uint32_t>(offset + localCorners[0]);
            const auto b = static_cast<std::uint32_t>(offset + localCorners[1]);
            const auto c = static_cast<std::uint32_t>(offset + localCorners[2]);
            if (!nondegenerate(model.vertices[a], model.vertices[b], model.vertices[c])) {
                fail(Kind::Primitive, context, "triangle is degenerate");
            }
            const auto color = faceColor(attrs, material, localCorners, context);
            const auto alpha = static_cast<std::uint8_t>(std::lround((1.0 - color[3]) * 255.0));
            if (material.texture) {
                FaceUv uv{};
                for (std::size_t corner = 0; corner < 3; ++corner) {
                    uv[corner] = readFloats<2>(*attrs.uv, localCorners[corner], Kind::Texture, context);
                }
                mappings.push_back({model.faces.size(), uv, context});
            }
            model.faces.push_back(Face{.a = a, .b = b, .c = c,
                .color = material.texture.value_or(nativeColor(color)), .alpha = alpha,
                .skin = std::nullopt, .textureId = material.texture, .textureMappingIndex = std::nullopt});
        }
    }
};

std::vector<const cgltf_node*> modelNodes(const cgltf_data& data) {
    const auto* scene = data.scene ? data.scene : data.scenes_count == 1 ? data.scenes : nullptr;
    if (!scene || scene->nodes_count == 0 || data.extensions_required_count || data.animations_count) {
        fail(Kind::Scene, "Scene", "requires one active scene without required extensions or animation clips");
    }

    std::vector<const cgltf_node*> model;
    std::vector<bool> visited(data.nodes_count);
    for (std::size_t root = 0; root < scene->nodes_count; ++root) {
        std::vector<const cgltf_node*> nodes;
        std::vector<const cgltf_node*> pending{scene->nodes[root]};
        while (!pending.empty()) {
            const auto* node = pending.back();
            pending.pop_back();
            const auto index = static_cast<std::size_t>(node - data.nodes);
            if (visited[index]) {
                fail(Kind::Scene, "Scene", "node appears more than once in the active hierarchy");
            }
            visited[index] = true;
            if (node->mesh) {
                nodes.push_back(node);
            }
            for (std::size_t child = node->children_count; child > 0; --child) {
                pending.push_back(node->children[child - 1]);
            }
        }
        if (!nodes.empty()) {
            if (!model.empty()) {
                fail(Kind::Scene, "Scene", "more than one root contains meshes");
            }
            model = std::move(nodes);
        }
    }
    if (model.empty()) {
        fail(Kind::Scene, "Scene", "active hierarchy has no mesh");
    }
    return model;
}

}

ModelCompiler::ModelCompiler(const eld::assets::image::TextureStore& textures)
    : textures_(&textures) {}

NativeModel ModelCompiler::compile(const GltfDocument& document) const {
    const auto& graph = document.structures();
    const auto nodes = modelNodes(graph);
    const auto* skin = nodes.front()->skin;
    Compilation compilation{.document = graph, .textures = textures_, .model = {}, .mappings = {}};
    for (const auto* node : nodes) {
        if (node->skin != skin) {
            fail(Kind::Skin, "Scene", "native vertex skinning requires one joint table for all mesh nodes");
        }
        compilation.addNode(*node);
    }
    resolveMappings(compilation.model, compilation.mappings);
    validateNativeLimits(compilation.model);
    return std::move(compilation.model);
}

}
