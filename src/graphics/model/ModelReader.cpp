#include "ModelReader.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <limits>
#include <memory>
#include <numeric>
#include <set>
#include <tuple>

#include <cgltf.h>
#include <yyjson.h>

#include "gltf/GlbInput.h"
#include "gltf/GltfReadError.h"
#include "image/JpegReader.h"
#include "image/PngReader.h"
#include "ModelCompileError.h"

namespace eld::graphics {

namespace detail {
ModelDocument readObj(std::span<const std::uint8_t> bytes, const std::filesystem::path* directory);
}

namespace {

using Kind = ModelCompileErrorKind;
namespace doc = model_document;
using Matrix = std::array<double, 16>;
constexpr double PositionTolerance = 0.0001;
constexpr std::size_t NativeCount = std::numeric_limits<std::uint16_t>::max();

[[noreturn]] void fail(Kind kind, const std::string& context, const std::string& message) {
    throw ModelCompileError(kind, context + ": " + message);
}

math::Mat4 local(const cgltf_node& node, const std::string& context) {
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
    math::Mat4 matrix;
    for (std::size_t column = 0; column < 4; ++column) {
        std::copy_n(values.begin() + column * 4, 4, matrix.m[column]);
    }
    return matrix;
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

struct Attributes {
    const cgltf_accessor* position = nullptr;
    const cgltf_accessor* uv = nullptr;
    const cgltf_accessor* color = nullptr;
    const cgltf_accessor* normal = nullptr;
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
            case cgltf_attribute_type_normal: target = &result.normal; break;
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
    if (result.normal && !floats(result.normal, cgltf_type_vec3)) {
        fail(Kind::Accessor, context, "NORMAL requires dense FLOAT VEC3 data");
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

std::optional<std::uint16_t> textureId(const cgltf_material& material, const std::string& context) {
    using Json = std::unique_ptr<yyjson_doc, decltype(&yyjson_doc_free)>;
    const std::string_view extras = material.extras.data ? material.extras.data : "";
    const Json doc(yyjson_read(extras.data(), extras.size(), 0), &yyjson_doc_free);
    if (!doc || !yyjson_is_obj(yyjson_doc_get_root(doc.get()))) {
        return {};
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
        return {};
    }
    return *result;
}

RgbaImage readImage(const cgltf_image& image, const std::string& context) {
    if (!image.buffer_view || !image.mime_type) {
        fail(Kind::Texture, context, "imported images require an embedded PNG or JPEG buffer view");
    }
    const auto& view = *image.buffer_view;
    const auto* first = cgltf_buffer_view_data(&view);
    if (!first) {
        fail(Kind::Texture, context, "image bytes are unavailable");
    }
    const std::span data(first, view.size);
    const std::string_view mime(image.mime_type);
    if (mime == "image/png") {
        return PngReader{}.read(data);
    }
    if (mime == "image/jpeg") {
        return JpegReader{}.read(data);
    }
    fail(Kind::Texture, context, "unsupported embedded image type");
}

struct Import {
    ModelDocument result;
    std::map<const cgltf_material*, ModelElementId> materials;
    std::map<std::pair<const cgltf_mesh*, const cgltf_skin*>, ModelElementId> meshes;
    struct Rig {
        ModelElementId skeleton;
        std::vector<ModelElementId> joints;
        std::map<ModelElementId, math::Mat4> inverseBind;
    };
    std::map<const cgltf_skin*, Rig> rigs;

    ModelElementId texture(const cgltf_texture_view& view, std::optional<std::uint16_t> native,
                           const std::string& context) {
        if (view.texcoord != 0 || view.has_transform || !view.texture->image || view.texture->extensions_count) {
            fail(Kind::Texture, context, "requires a regular TEXCOORD_0 texture");
        }
        const auto* sampler = view.texture->sampler;
        if (sampler && (sampler->wrap_s != cgltf_wrap_mode_clamp_to_edge ||
                        sampler->wrap_t != cgltf_wrap_mode_repeat ||
                        (sampler->mag_filter != cgltf_filter_type_undefined && sampler->mag_filter != cgltf_filter_type_nearest) ||
                        (sampler->min_filter != cgltf_filter_type_undefined && sampler->min_filter != cgltf_filter_type_nearest))) {
            fail(Kind::Texture, context, "unsupported texture sampling settings");
        }
        const auto id = result.allocateId();
        doc::Texture output;
        if (view.texture->name) {
            output.name = view.texture->name;
        }
        output.source = native ? decltype(output.source){*native} :
            decltype(output.source){readImage(*view.texture->image, context)};
        result.textures.emplace(id, std::move(output));
        return id;
    }

    std::optional<ModelElementId> material(const cgltf_material* source, const std::string& context) {
        if (!source) {
            return {};
        }
        if (const auto found = materials.find(source); found != materials.end()) {
            return found->second;
        }
        const auto& pbr = source->pbr_metallic_roughness;
        if (source->extensions_count || source->occlusion_texture.texture || source->emissive_texture.texture ||
            pbr.metallic_roughness_texture.texture) {
            fail(Kind::Material, context, "unsupported material extension or map");
        }
        const auto id = result.allocateId();
        auto& target = result.materials[id];
        if (source->name) {
            target.name = source->name;
        }
        target.color = {pbr.base_color_factor[0], pbr.base_color_factor[1], pbr.base_color_factor[2]};
        target.opacity = pbr.base_color_factor[3];
        target.alphaMode = source->alpha_mode == cgltf_alpha_mode_blend ? doc::AlphaMode::Blend :
            source->alpha_mode == cgltf_alpha_mode_mask ? doc::AlphaMode::Mask : doc::AlphaMode::Opaque;
        target.alphaCutoff = source->alpha_cutoff;
        target.emissive = {source->emissive_factor[0], source->emissive_factor[1], source->emissive_factor[2]};
        // Retain the accepted GLB defaults used by the native authoring pipeline.
        const bool neutral = (pbr.metallic_factor == 0 || pbr.metallic_factor == 1) &&
            (pbr.roughness_factor == 1 || (pbr.metallic_factor == 0 && pbr.roughness_factor == 0.5f));
        if (!neutral) {
            target.metallic = pbr.metallic_factor;
            target.roughness = pbr.roughness_factor;
        }
        target.doubleSided = source->double_sided;
        target.unlit = source->unlit;
        if (pbr.base_color_texture.texture) {
            target.baseColorTexture = texture(pbr.base_color_texture, textureId(*source, context), context);
        }
        if (source->normal_texture.texture) {
            target.normalTexture = texture(source->normal_texture, {}, context);
        }
        materials.emplace(source, id);
        return id;
    }

    const Rig& rig(const cgltf_skin& source, const std::string& context) {
        if (const auto found = rigs.find(&source); found != rigs.end()) {
            return found->second;
        }
        const auto skeletonId = result.allocateId();
        auto& skeleton = result.skeletons[skeletonId];
        if (source.name) {
            skeleton.name = source.name;
        }
        Rig target{.skeleton = skeletonId};
        std::map<const cgltf_node*, ModelElementId> mapped;
        for (std::size_t i = 0; i < source.joints_count; ++i) {
            const auto id = result.allocateId();
            if (!mapped.emplace(source.joints[i], id).second) {
                fail(Kind::Skin, context, "skin lists the same joint twice");
            }
            target.joints.push_back(id);
        }
        for (std::size_t i = 0; i < source.joints_count; ++i) {
            const auto* node = source.joints[i];
            doc::Joint joint;
            if (node->name) {
                joint.name = node->name;
            }
            joint.bindTransform = local(*node, context);
            for (auto* parent = node->parent; parent; parent = parent->parent) {
                if (const auto found = mapped.find(parent); found != mapped.end()) {
                    joint.parent = found->second;
                    break;
                }
                joint.bindTransform = joint.bindTransform * local(*parent, context);
            }
            const auto id = target.joints[i];
            skeleton.joints.emplace(id, std::move(joint));
            if (source.inverse_bind_matrices) {
                const auto& access = *source.inverse_bind_matrices;
                if (!floats(&access, cgltf_type_mat4) || access.count != source.joints_count) {
                    fail(Kind::Skin, context, "invalid inverse bind matrix accessor");
                }
                const auto values = readFloats<16>(access, i, Kind::Skin, context);
                math::Mat4 inverse;
                for (unsigned column = 0; column < 4; ++column) {
                    std::copy_n(values.begin() + column * 4, 4, inverse.m[column]);
                }
                target.inverseBind.emplace(id, inverse);
            }
        }
        return rigs.emplace(&source, std::move(target)).first->second;
    }

    void addWeights(doc::Skin& skin, const Rig& rig, ModelElementId vertex, const Attributes& attr,
                    std::size_t index, const std::string& context) {
        std::array<cgltf_uint, 4> joints{};
        if (!cgltf_accessor_read_uint(attr.joints, index, joints.data(), joints.size())) {
            fail(Kind::Skin, context, "cannot read joint indices");
        }
        const auto weights = readFloats<4>(*attr.weights, index, Kind::Skin, context);
        std::map<ModelElementId, double> combined;
        for (std::size_t i = 0; i < joints.size(); ++i) {
            if (joints[i] >= rig.joints.size() || !inUnitRange(weights[i])) {
                fail(Kind::Skin, context, "invalid joint influence");
            }
            if (weights[i] != 0) {
                combined[rig.joints[joints[i]]] += weights[i];
            }
        }
        double sum = 0;
        for (const auto& [id, weight] : combined) {
            sum += weight;
        }
        if (std::abs(sum - 1.0) > PositionTolerance) {
            fail(Kind::Skin, context, "skin weights do not sum to one");
        }
        for (const auto& [id, weight] : combined) {
            skin.weights.push_back({vertex, id, static_cast<float>(weight / sum)});
        }
    }

    ModelElementId mesh(const cgltf_node& node, const std::string& context) {
        const auto [cached, inserted] = meshes.try_emplace({node.mesh, node.skin}, 0);
        if (!inserted) {
            return cached->second;
        }
        if (!node.mesh->primitives_count || node.weights_count || node.mesh->weights_count ||
            node.has_mesh_gpu_instancing || node.extensions_count) {
            fail(Kind::Primitive, context, "unsupported empty, morphed or extended mesh");
        }
        const auto id = result.allocateId();
        cached->second = id;
        auto& target = result.meshes[id];
        if (node.mesh->name) {
            target.name = node.mesh->name;
        }
        const auto* skeleton = node.skin ? &rig(*node.skin, context) : nullptr;
        auto* skin = skeleton ? &result.skins.emplace(result.allocateId(), doc::Skin{
            .mesh = id, .skeleton = skeleton->skeleton, .inverseBind = skeleton->inverseBind}).first->second : nullptr;
        std::map<std::array<const cgltf_accessor*, 3>, std::vector<ModelElementId>> vertices;
        for (std::size_t i = 0; i < node.mesh->primitives_count; ++i) {
            const auto& primitive = node.mesh->primitives[i];
            const auto label = context + " primitive " + std::to_string(i);
            if (primitive.type != cgltf_primitive_type_triangles || primitive.targets_count ||
                primitive.has_draco_mesh_compression || primitive.extensions_count || primitive.mappings_count) {
                fail(Kind::Primitive, label, "requires ordinary TRIANGLES without morph targets or extensions");
            }
            const auto attr = attributes(primitive, node.skin, label);
            const auto surface = material(primitive.material, label);
            const auto [range, newVertices] = vertices.try_emplace({attr.position, attr.joints, attr.weights});
            auto& ids = range->second;
            if (newVertices) {
                for (std::size_t v = 0; v < attr.position->count; ++v) {
                    const auto position = readFloats<3>(*attr.position, v, Kind::Coordinate, label);
                    const auto vertex = result.allocateId();
                    target.vertices.emplace(vertex, doc::Vertex{{position[0], position[1], position[2]}, {}});
                    ids.push_back(vertex);
                    if (skin) {
                        addWeights(*skin, *skeleton, vertex, attr, v, label);
                    }
                }
            }
            const auto* indices = primitive.indices;
            if (indices && (!present(indices, cgltf_type_scalar) || indices->normalized ||
                (indices->component_type != cgltf_component_type_r_8u &&
                 indices->component_type != cgltf_component_type_r_16u &&
                 indices->component_type != cgltf_component_type_r_32u))) {
                fail(Kind::Index, label, "indices must be dense unnormalized unsigned scalars");
            }
            const auto count = indices ? indices->count : ids.size();
            if (!count || count % 3) {
                fail(Kind::Index, label, "triangle index count must be a positive multiple of three");
            }
            for (std::size_t j = 0; j < count; j += 3) {
                std::array<std::size_t, 3> localIndices{};
                std::array<ModelElementId, 3> corners{};
                for (std::size_t c = 0; c < 3; ++c) {
                    const auto index = indices ? cgltf_accessor_read_index(indices, j + c) : j + c;
                    if (index >= ids.size()) {
                        fail(Kind::Index, label, "index is outside POSITION");
                    }
                    localIndices[c] = index;
                    corners[c] = ids[index];
                }
                auto& face = target.faces.at(result.addFace(target, corners));
                face.material = surface;
                if (attr.normal) {
                    face.shading = doc::Shading::Authored;
                }
                for (std::size_t c = 0; c < corners.size(); ++c) {
                    auto& corner = face.corners[c];
                    const auto index = localIndices[c];
                    if (attr.uv) {
                        const auto uv = readFloats<2>(*attr.uv, index, Kind::Texture, label);
                        corner.uv = math::Vec2{uv[0], uv[1]};
                    }
                    if (attr.color) {
                        auto color = readFloats<4>(*attr.color, index, Kind::Material, label);
                        if (attr.color->type == cgltf_type_vec3) {
                            color[3] = 1;
                        }
                        corner.color = math::Vec4{color[0], color[1], color[2], color[3]};
                    }
                    if (attr.normal) {
                        const auto normal = readFloats<3>(*attr.normal, index, Kind::Accessor, label);
                        corner.normal = math::Vec3{normal[0], normal[1], normal[2]};
                    }
                }
            }
        }
        result.rebuildEdges(target);
        return id;
    }
};

ModelDocument importGlb(const cgltf_data& graph) {
    const auto* scene = graph.scene ? graph.scene : graph.scenes_count == 1 ? graph.scenes : nullptr;
    if (!scene || graph.extensions_required_count) {
        fail(Kind::Scene, "GLB", "requires an active scene without required extensions");
    }
    Import importer;
    std::map<const cgltf_node*, ModelElementId> visited;
    using Pending = std::pair<const cgltf_node*, std::optional<ModelElementId>>;
    std::vector<Pending> pending;
    for (std::size_t i = scene->nodes_count; i > 0; --i) {
        pending.emplace_back(scene->nodes[i - 1], std::nullopt);
    }
    while (!pending.empty()) {
        const auto [source, parent] = pending.back();
        pending.pop_back();
        const auto id = importer.result.allocateId();
        if (!visited.emplace(source, id).second) {
            fail(Kind::Scene, "GLB", "node appears more than once in the active hierarchy");
        }
        const auto label = "Node " + std::to_string(source - graph.nodes);
        auto& node = importer.result.nodes[id];
        if (source->camera || source->light || source->extensions_count) {
            fail(Kind::Scene, label, "unsupported scene camera, light or extension");
        }
        if (source->name) {
            node.name = source->name;
        }
        node.parent = parent;
        node.local = local(*source, label);
        if (source->mesh) {
            node.mesh = importer.mesh(*source, label);
        }
        for (std::size_t child = source->children_count; child > 0; --child) {
            pending.emplace_back(source->children[child - 1], id);
        }
    }
    for (std::size_t i = 0; i < graph.animations_count; ++i) {
        const auto& source = graph.animations[i];
        const auto context = "Animation " + std::to_string(i);
        if (source.extensions_count) {
            fail(Kind::Scene, context, "unsupported animation extension");
        }
        doc::AnimationClip clip;
        if (source.name) clip.name = source.name;
        for (std::size_t j = 0; j < source.channels_count; ++j) {
            const auto& channel = source.channels[j];
            const auto node = visited.find(channel.target_node);
            if (node == visited.end() || !channel.sampler || channel.extensions_count) {
                fail(Kind::Scene, context, "animation targets must be active scene nodes");
            }
            const bool rotation = channel.target_path == cgltf_animation_path_type_rotation;
            if (!rotation && channel.target_path != cgltf_animation_path_type_translation &&
                channel.target_path != cgltf_animation_path_type_scale) {
                fail(Kind::Scene, context, "unsupported animation property");
            }
            const auto& sampler = *channel.sampler;
            if ((sampler.interpolation != cgltf_interpolation_type_linear &&
                 sampler.interpolation != cgltf_interpolation_type_step) ||
                !floats(sampler.input, cgltf_type_scalar) ||
                !floats(sampler.output, rotation ? cgltf_type_vec4 : cgltf_type_vec3) ||
                sampler.input->count != sampler.output->count) {
                fail(Kind::Scene, context, "unsupported interpolation or animation accessor layout");
            }
            doc::Track track{
                .target = node->second,
                .channel = rotation ? doc::Channel::Rotation : channel.target_path == cgltf_animation_path_type_scale
                    ? doc::Channel::Scale : doc::Channel::Translation,
                .interpolation = sampler.interpolation == cgltf_interpolation_type_step
                    ? doc::Interpolation::Step : doc::Interpolation::Linear
            };
            for (std::size_t k = 0; k < sampler.input->count; ++k) {
                const auto time = readFloats<1>(*sampler.input, k, Kind::Scene, context)[0];
                if (time < 0 || (!track.keyframes.empty() && time <= track.keyframes.back().time)) {
                    fail(Kind::Scene, context, "animation keys must have increasing nonnegative times");
                }
                const auto sample = readFloats<4>(*sampler.output, k, Kind::Scene, context);
                if (rotation && std::abs(std::inner_product(sample.begin(), sample.end(), sample.begin(), 0.0) - 1) > PositionTolerance) {
                    fail(Kind::Scene, context, "animation rotation must be a unit quaternion");
                }
                clip.duration = std::max(clip.duration, time);
                track.keyframes.push_back({time, {sample[0], sample[1], sample[2], rotation ? sample[3] : 0}});
            }
            clip.tracks.push_back(std::move(track));
        }
        importer.result.animations.emplace(importer.result.allocateId(), std::move(clip));
    }
    importer.result.validate();
    return std::move(importer.result);
}

}

ModelDocument ModelReader::read(const std::filesystem::path& path) const {
    const auto suffix = path.extension();
    if (suffix != ".glb" && suffix != ".obj") {
        throw std::invalid_argument("Unsupported model import extension: " + suffix.string());
    }
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    const auto size = input.tellg();
    if (size < 0 || size > 256 * 1024 * 1024) {
        throw GltfReadError(GltfReadErrorKind::Io, "Could not open a supported model file at " + path.string());
    }
    input.seekg(0);
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
    if (!input.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()))) {
        throw GltfReadError(GltfReadErrorKind::Io, "Could not read model bytes at " + path.string());
    }
    if (suffix == ".obj") {
        const auto directory = path.parent_path();
        return detail::readObj(bytes, &directory);
    }
    return read(bytes);
}

ModelDocument ModelReader::read(std::span<const std::uint8_t> bytes, ModelFileFormat format) const {
    if (format == ModelFileFormat::Glb) {
        return importGlb(*detail::parseGlb(bytes));
    }
    return detail::readObj(bytes, nullptr);
}

}
