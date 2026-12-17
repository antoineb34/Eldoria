#include "model/format/GlbReader.h"

#include "ReadModelFile.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <map>
#include <tuple>
#include <charconv>
#include <limits>
#include <memory>
#include <string_view>
#include <utility>

namespace {

int gltfInt(const char* text) {
    const std::string_view value(text);
    int result{};
    const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), result);
    return error == std::errc{} && end == value.data() + value.size() && result < std::numeric_limits<int>::max()
        ? result : std::numeric_limits<int>::min();
}

long long gltfSize(const char* text) {
    const std::string_view value(text);
    long long result{};
    const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), result);
    return error == std::errc{} && end == value.data() + value.size() && result >= 0
        ? result : std::numeric_limits<long long>::max();
}

}

#define CGLTF_ATOI gltfInt
#define CGLTF_ATOLL gltfSize
#define CGLTF_IMPLEMENTATION
#include <cgltf.h>
#include <yyjson.h>

#include "image/JpegReader.h"
#include "image/PngReader.h"
#include "model/ModelCompileError.h"

namespace eld::graphics {
namespace {

using Kind = ModelReadErrorKind;
using Bytes = std::span<const std::uint8_t>;

[[noreturn]] void fail(Kind kind, const std::string& context) {
    throw ModelReadError(kind, context);
}

std::uint32_t little32(Bytes bytes) {
    return std::uint32_t{bytes[0]} | (std::uint32_t{bytes[1]} << 8) |
           (std::uint32_t{bytes[2]} << 16) | (std::uint32_t{bytes[3]} << 24);
}

struct Chunks {
    Bytes json;
    Bytes binary;
};

Chunks split(Bytes bytes) {
    if (bytes.size() < 12 || little32(bytes) != 0x46546c67 || little32(bytes.subspan(4)) != 2) {
        fail(Kind::Header, "Expected a GLB 2.0 header");
    }
    if (little32(bytes.subspan(8)) != bytes.size()) {
        fail(Kind::Header, "GLB declared size differs from the supplied bytes");
    }

    Chunks chunks;
    std::size_t ordinal = 0;
    for (std::size_t offset = 12; offset < bytes.size(); ++ordinal) {
        if (bytes.size() - offset < 8) {
            fail(Kind::Chunk, "Truncated GLB chunk header");
        }
        const auto length = little32(bytes.subspan(offset));
        const auto type = little32(bytes.subspan(offset + 4));
        offset += 8;
        if (length % 4 || length > bytes.size() - offset) {
            fail(Kind::Chunk, "GLB chunk is misaligned or exceeds the file");
        }
        const auto payload = bytes.subspan(offset, length);
        offset += length;
        if (type == 0x4e4f534a) {
            if (ordinal != 0 || payload.empty()) {
                fail(Kind::Chunk, "The first GLB chunk must contain one JSON document");
            }
            chunks.json = payload;
        } else if (type == 0x004e4942) {
            if (ordinal != 1 || payload.empty()) {
                fail(Kind::Chunk, "The GLB BIN chunk must immediately follow its JSON chunk");
            }
            chunks.binary = payload;
        } else if (ordinal == 0) {
            fail(Kind::Chunk, "The first GLB chunk is not JSON");
        }
    }
    if (chunks.json.empty()) {
        fail(Kind::Chunk, "GLB is missing its JSON chunk");
    }
    return chunks;
}

void unsignedValue(yyjson_val* value, const char* field) {
    if (!yyjson_is_uint(value) || yyjson_get_uint(value) >= std::numeric_limits<int>::max()) {
        fail(Kind::Bounds, std::string("Invalid GLB unsigned field ") + field);
    }
}

void unsignedField(yyjson_val* object, const char* field, bool required = false) {
    auto* value = yyjson_obj_get(object, field);
    if (value || required) {
        unsignedValue(value, field);
    }
}

template<class Function>
void objects(yyjson_val* parent, const char* name, Function consume) {
    auto* array = yyjson_obj_get(parent, name);
    if (!array) {
        return;
    }
    if (!yyjson_is_arr(array)) {
        fail(Kind::Structure, std::string("Expected a glTF array for ") + name);
    }
    std::size_t index, count;
    yyjson_val* item;
    yyjson_arr_foreach(array, index, count, item) {
        if (!yyjson_is_obj(item)) {
            fail(Kind::Structure, std::string("Expected a glTF object in ") + name);
        }
        consume(item);
    }
}

void references(yyjson_val* object, const char* key) {
    auto* entry = yyjson_obj_get(object, key);
    if (entry && !yyjson_is_arr(entry)) {
        fail(Kind::Structure, std::string("Expected glTF array of references for ") + key);
    }
    std::size_t index, count;
    yyjson_val* value;
    yyjson_arr_foreach(entry, index, count, value) {
        unsignedValue(value, key);
    }
}

void validateJson(Bytes json) {
    using Json = std::unique_ptr<yyjson_doc, decltype(&yyjson_doc_free)>;
    const Json doc(yyjson_read(reinterpret_cast<const char*>(json.data()), json.size(), 0), &yyjson_doc_free);
    if (!doc || !yyjson_is_obj(yyjson_doc_get_root(doc.get()))) {
        fail(Kind::Json, "Invalid GLB JSON document");
    }
    auto* root = yyjson_doc_get_root(doc.get());
    const auto* version = yyjson_get_str(yyjson_obj_get(yyjson_obj_get(root, "asset"), "version"));
    if (!version || std::string_view(version) != "2.0") {
        fail(Kind::Structure, "GLB asset.version must be 2.0");
    }
    unsignedField(root, "scene");
    objects(root, "buffers", [](auto* buffer) {
        if (yyjson_obj_get(buffer, "uri")) {
            fail(Kind::ExternalUri, "GLB model buffers must use the embedded BIN chunk");
        }
        unsignedField(buffer, "byteLength", true);
    });
    objects(root, "bufferViews", [](auto* view) {
        unsignedField(view, "buffer", true);
        unsignedField(view, "byteLength", true);
        unsignedField(view, "byteOffset");
        unsignedField(view, "byteStride");
    });
    objects(root, "accessors", [](auto* accessor) {
        unsignedField(accessor, "bufferView");
        unsignedField(accessor, "byteOffset");
        unsignedField(accessor, "count", true);
        unsignedField(accessor, "componentType", true);
        if (!yyjson_is_str(yyjson_obj_get(accessor, "type"))) {
            fail(Kind::Structure, "Missing or invalid glTF accessor type");
        }
        if (auto* sparse = yyjson_obj_get(accessor, "sparse")) {
            auto* indices = yyjson_obj_get(sparse, "indices");
            auto* values = yyjson_obj_get(sparse, "values");
            unsignedField(sparse, "count", true);
            unsignedField(indices, "bufferView", true);
            unsignedField(indices, "byteOffset");
            unsignedField(indices, "componentType", true);
            unsignedField(values, "bufferView", true);
            unsignedField(values, "byteOffset");
        }
    });
    objects(root, "images", [](auto* image) {
        unsignedField(image, "bufferView");
        if (auto* uri = yyjson_obj_get(image, "uri")) {
            const auto* value = yyjson_get_str(uri);
            if (!value || !std::string_view(value).starts_with("data:")) {
                fail(Kind::ExternalUri, "External GLB image URIs are unsupported");
            }
        }
    });
    objects(root, "textures", [](auto* texture) {
        unsignedField(texture, "sampler");
        unsignedField(texture, "source");
    });
    objects(root, "materials", [](auto* material) {
        if (auto* extensions = yyjson_obj_get(material, "extensions")) {
            if (!yyjson_is_obj(extensions)) {
                fail(Kind::Structure, "GLB material extensions must be an object");
            }
            std::size_t index, count;
            yyjson_val *key, *value;
            yyjson_obj_foreach(extensions, index, count, key, value) {
                if (!yyjson_equals_str(key, "KHR_materials_unlit") || !yyjson_is_obj(value)) {
                    fail(Kind::Unsupported, "Unsupported GLB material extension");
                }
            }
        }
        auto* alpha = yyjson_obj_get(material, "alphaMode");
        if (alpha && !yyjson_equals_str(alpha, "OPAQUE") &&
            !yyjson_equals_str(alpha, "MASK") && !yyjson_equals_str(alpha, "BLEND")) {
            fail(Kind::Structure, "Unknown glTF alphaMode");
        }
        auto* pbr = yyjson_obj_get(material, "pbrMetallicRoughness");
        if (pbr && !yyjson_is_obj(pbr)) {
            fail(Kind::Structure, "Invalid glTF metallic-roughness material");
        }
        for (const auto* field : {"metallicFactor", "roughnessFactor"}) {
            auto* value = yyjson_obj_get(pbr, field);
            if (value && !yyjson_is_num(value)) {
                fail(Kind::Structure, std::string("Invalid glTF material ") + field);
            }
        }
        if (auto* color = yyjson_obj_get(pbr, "baseColorFactor")) {
            if (!yyjson_is_arr(color) || yyjson_arr_size(color) != 4) {
                fail(Kind::Structure, "Invalid glTF baseColorFactor");
            }
            std::size_t index, count;
            yyjson_val* element;
            yyjson_arr_foreach(color, index, count, element) {
                if (!yyjson_is_num(element)) {
                    fail(Kind::Structure, "Nonnumeric glTF baseColorFactor");
                }
            }
        }
        for (const auto* field : {"normalTexture", "occlusionTexture", "emissiveTexture",
                                  "baseColorTexture", "metallicRoughnessTexture"}) {
            auto* texture = yyjson_obj_get(material, field);
            if (!texture) {
                texture = yyjson_obj_get(pbr, field);
            }
            if (texture) {
                unsignedField(texture, "index", true);
                unsignedField(texture, "texCoord");
            }
        }
    });
    objects(root, "nodes", [](auto* node) {
        unsignedField(node, "mesh");
        unsignedField(node, "skin");
        references(node, "children");
        for (const auto* field : {"matrix", "translation", "rotation", "scale"}) {
            auto* array = yyjson_obj_get(node, field);
            if (!array) {
                continue;
            }
            if (!yyjson_is_arr(array)) {
                fail(Kind::Structure, std::string("Invalid glTF node ") + field);
            }
            std::size_t index, count;
            yyjson_val* entry;
            yyjson_arr_foreach(array, index, count, entry) {
                if (!yyjson_is_num(entry)) {
                    fail(Kind::Structure, std::string("Nonnumeric glTF node ") + field);
                }
            }
        }
    });
    objects(root, "scenes", [](auto* scene) { references(scene, "nodes"); });
    objects(root, "skins", [](auto* skin) {
        references(skin, "joints");
        unsignedField(skin, "inverseBindMatrices");
        unsignedField(skin, "skeleton");
    });
    objects(root, "animations", [](auto* animation) {
        objects(animation, "samplers", [](auto* sampler) {
            unsignedField(sampler, "input", true);
            unsignedField(sampler, "output", true);
        });
        objects(animation, "channels", [](auto* channel) {
            unsignedField(channel, "sampler", true);
            auto* target = yyjson_obj_get(channel, "target");
            unsignedField(target, "node", true);
            if (!yyjson_is_str(yyjson_obj_get(target, "path"))) {
                fail(Kind::Structure, "GLB animation channel requires a target path");
            }
        });
    });
    objects(root, "meshes", [](auto* mesh) {
        if (!yyjson_is_arr(yyjson_obj_get(mesh, "primitives"))) {
            fail(Kind::Structure, "Missing glTF mesh primitives");
        }
        objects(mesh, "primitives", [](auto* primitive) {
            unsignedField(primitive, "indices");
            unsignedField(primitive, "material");
            unsignedField(primitive, "mode");
            auto* attributes = yyjson_obj_get(primitive, "attributes");
            if (!yyjson_is_obj(attributes)) {
                fail(Kind::Structure, "Expected glTF primitive attribute object");
            }
            std::size_t index, count;
            yyjson_val *key, *value;
            yyjson_obj_foreach(attributes, index, count, key, value) {
                unsignedValue(value, "attribute accessor");
            }
        });
    });
}

void viewRange(const cgltf_buffer_view* view, std::size_t offset, std::size_t count,
               std::size_t stride, std::size_t element, std::size_t alignment) {
    if (!view || offset > view->size || stride < element || alignment == 0 ||
        offset % alignment || view->offset % alignment || stride % alignment ||
        element > view->size - offset || count == 0 ||
        count - 1 > (view->size - offset - element) / stride) {
        fail(Kind::Bounds, "GLB accessor is misaligned or exceeds its buffer view");
    }
}

void validate(cgltf_data& data, Bytes binary) {
    if (data.buffers_count != (binary.empty() ? 0u : 1u)) {
        fail(Kind::Bounds, "GLB buffers must match the embedded BIN chunk");
    }
    if (!binary.empty()) {
        const auto length = data.buffers[0].size;
        if (length == 0 || length > binary.size() || binary.size() - length > 3 ||
            std::ranges::any_of(binary.subspan(length), [](auto value) { return value != 0; })) {
            fail(Kind::Bounds, "GLB BIN length or padding differs from its declared buffer");
        }
    }
    for (std::size_t index = 0; index < data.buffer_views_count; ++index) {
        const auto& view = data.buffer_views[index];
        if (!view.buffer || view.size == 0 || view.offset > view.buffer->size ||
            view.size > view.buffer->size - view.offset ||
            (view.stride && (view.stride < 4 || view.stride > 252 || view.stride % 4))) {
            fail(Kind::Bounds, "Invalid GLB buffer view " + std::to_string(index));
        }
        if (view.has_meshopt_compression) {
            fail(Kind::Structure, "Compressed GLB buffer views are unsupported");
        }
    }
    for (std::size_t index = 0; index < data.accessors_count; ++index) {
        const auto& accessor = data.accessors[index];
        const auto component = cgltf_component_size(accessor.component_type);
        const auto size = cgltf_calc_size(accessor.type, accessor.component_type);
        if (!component || !size || accessor.count == 0 || accessor.type == cgltf_type_invalid ||
            (accessor.normalized && (accessor.component_type == cgltf_component_type_r_32u ||
                                     accessor.component_type == cgltf_component_type_r_32f))) {
            fail(Kind::Structure, "Invalid component type, count or normalization for GLB accessor " + std::to_string(index));
        }
        if (accessor.buffer_view) {
            viewRange(accessor.buffer_view, accessor.offset, accessor.count, accessor.stride, size, component);
        } else if (accessor.offset) {
            fail(Kind::Bounds, "A GLB accessor without a buffer view cannot have a byte offset");
        }
        if (accessor.is_sparse) {
            const auto& sparse = accessor.sparse;
            const auto indexSize = cgltf_component_size(sparse.indices_component_type);
            if (sparse.count > accessor.count ||
                (sparse.indices_component_type != cgltf_component_type_r_8u &&
                 sparse.indices_component_type != cgltf_component_type_r_16u &&
                 sparse.indices_component_type != cgltf_component_type_r_32u)) {
                fail(Kind::Structure, "Invalid GLB sparse accessor indices");
            }
            viewRange(sparse.indices_buffer_view, sparse.indices_byte_offset, sparse.count, indexSize, indexSize, indexSize);
            viewRange(sparse.values_buffer_view, sparse.values_byte_offset, sparse.count, size, size, component);
        }
    }
    // cgltf checks the object graph before buffer access is enabled.
    // The compiler checks index values against the chosen primitive.
    if (cgltf_validate(&data) != cgltf_result_success) {
        fail(Kind::Structure, "Invalid glTF object graph or accessor references");
    }
}


using namespace model;
using CompileKind = ModelCompileErrorKind;

[[noreturn]] void interpret(CompileKind kind, const char* message) {
    throw ModelCompileError(kind, message);
}

std::string name(const char* label) {
    return label ? label : "";
}

bool present(const cgltf_accessor* accessor, cgltf_type shape) {
    return accessor && accessor->type == shape && accessor->buffer_view && !accessor->is_sparse;
}

bool floats(const cgltf_accessor* accessor, cgltf_type shape) {
    return present(accessor, shape) && accessor->component_type == cgltf_component_type_r_32f && !accessor->normalized;
}

bool unitValues(const cgltf_accessor* accessor, cgltf_type shape) {
    return floats(accessor, shape) || (present(accessor, shape) && accessor->normalized &&
        (accessor->component_type == cgltf_component_type_r_8u || accessor->component_type == cgltf_component_type_r_16u));
}

template <std::size_t Count>
std::array<float, Count> values(const cgltf_accessor& accessor, std::size_t index, CompileKind kind) {
    std::array<float, Count> result{};
    if (index >= accessor.count || !cgltf_accessor_read_float(&accessor, index, result.data(), Count) ||
        !std::ranges::all_of(result, [](float value) { return std::isfinite(value); })) {
        interpret(kind, "GLB accessor contains an unreadable or nonfinite value");
    }
    return result;
}

math::Mat4 matrix(const std::array<float, 16>& components) {
    math::Mat4 result{};
    for (std::size_t column = 0; column < 4; ++column) {
        std::ranges::copy_n(components.begin() + column * 4, 4, result.m[column]);
    }
    return result;
}

Transform nodeTransform(const cgltf_node& node) {
    if (node.has_matrix && (node.has_scale || node.has_translation || node.has_rotation)) {
        interpret(CompileKind::Scene, "GLB node matrix and TRS are mutually exclusive");
    }
    Transform result;
    if (node.has_matrix) {
        std::array<float, 16> affine{};
        std::ranges::copy(node.matrix, affine.begin());
        result.affine = matrix(affine);
    } else {
        result.position = {node.translation[0], node.translation[1], node.translation[2]};
        result.rotation = {node.rotation[0], node.rotation[1], node.rotation[2], node.rotation[3]};
        result.scale = {node.scale[0], node.scale[1], node.scale[2]};
    }
    return result;
}

std::optional<assets::image::TextureId> nativeTexture(const cgltf_material& material) {
    if (!material.extras.data) {
        return std::nullopt;
    }
    using Json = std::unique_ptr<yyjson_doc, decltype(&yyjson_doc_free)>;
    const auto* extras = material.extras.data;
    const Json doc(yyjson_read(extras, std::char_traits<char>::length(extras), 0), &yyjson_doc_free);
    auto* root = doc ? yyjson_doc_get_root(doc.get()) : nullptr;
    std::optional<assets::image::TextureId> result;
    std::size_t index, count;
    yyjson_val *key, *value;
    yyjson_obj_foreach(root, index, count, key, value) {
        if (yyjson_equals_str(key, "eldoriaTextureId")) {
            if (result || !yyjson_is_uint(value) || yyjson_get_uint(value) > 65535) {
                interpret(CompileKind::Texture, "eldoriaTextureId must be one unsigned 16-bit native texture ID");
            }
            result = static_cast<assets::image::TextureId>(yyjson_get_uint(value));
        }
    }
    return result;
}

RgbaImage embeddedImage(const cgltf_image& image) {
    const auto decode = [](std::string_view mime, Bytes bytes) {
        if (mime == "image/png") {
            return PngReader{}.read(bytes);
        }
        if (mime == "image/jpeg") {
            return JpegReader{}.read(bytes);
        }
        fail(Kind::Unsupported, "GLB texture requires embedded PNG or JPEG");
    };
    if (image.buffer_view) {
        const auto* data = cgltf_buffer_view_data(image.buffer_view);
        return decode(image.mime_type ? image.mime_type : "", Bytes(data, image.buffer_view->size));
    }
    if (!image.uri) {
        fail(Kind::Structure, "GLB texture does not contain image data");
    }
    const std::string_view uri(image.uri);
    const auto separator = uri.find(',');
    if (!uri.starts_with("data:") || separator == std::string_view::npos ||
        !uri.substr(0, separator).ends_with(";base64")) {
        fail(Kind::ExternalUri, "GLB images require embedded base64 data or a buffer view");
    }
    const auto encoded = uri.substr(separator + 1);
    if (encoded.empty() || encoded.size() % 4 != 0) {
        fail(Kind::Structure, "Invalid base64 GLB image size");
    }
    const auto padding = encoded.ends_with("==") ? 2u : encoded.ends_with("=") ? 1u : 0u;
    constexpr std::string_view alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    if (encoded.substr(0, encoded.size() - padding).find_first_not_of(alphabet) != std::string_view::npos) {
        fail(Kind::Structure, "Invalid base64 GLB image");
    }
    const auto size = (encoded.size() / 4) * 3 - padding;
    cgltf_options options{};
    void* buffer = nullptr;
    if (cgltf_load_buffer_base64(&options, size, encoded.data(), &buffer) != cgltf_result_success) {
        fail(Kind::Structure, "Cannot decode base64 GLB image");
    }
    const std::unique_ptr<void, decltype(&std::free)> owned(buffer, &std::free);
    return decode(uri.substr(5, separator - 5 - std::string_view(";base64").size()),
                  Bytes(static_cast<const std::uint8_t*>(buffer), size));
}

TextureSampling sampling(const cgltf_sampler* sampler, bool native) {
    if (!sampler) {
        return native ? TextureSampling{} : TextureSampling{AddressMode::Repeat, AddressMode::Repeat, true};
    }
    const auto wrap = [](auto value) {
        switch (value) {
        case cgltf_wrap_mode_clamp_to_edge: return AddressMode::Clamp;
        case cgltf_wrap_mode_repeat: return AddressMode::Repeat;
        default: interpret(CompileKind::Texture, "GLB texture uses unsupported mirrored wrapping");
        }
    };
    using render::TextureFilter;
    using render::MipmapFilter;

    const auto baseFilter = [native](auto value) {
        switch (value) {
        case cgltf_filter_type_undefined:
            return native ? TextureFilter::Nearest : TextureFilter::Linear;
        case cgltf_filter_type_nearest:
        case cgltf_filter_type_nearest_mipmap_nearest:
        case cgltf_filter_type_nearest_mipmap_linear:
            return TextureFilter::Nearest;
        case cgltf_filter_type_linear:
        case cgltf_filter_type_linear_mipmap_nearest:
        case cgltf_filter_type_linear_mipmap_linear:
            return TextureFilter::Linear;
        default:
            interpret(CompileKind::Texture, "Invalid GLB texture filter");
        }
    };

    const auto min = baseFilter(sampler->min_filter);
    if (sampler->mag_filter != cgltf_filter_type_undefined &&
        sampler->mag_filter != cgltf_filter_type_nearest &&
        sampler->mag_filter != cgltf_filter_type_linear) {
        interpret(CompileKind::Texture, "Invalid GLB magnification filter");
    }

    const auto mag = baseFilter(sampler->mag_filter);

    auto mipmap = MipmapFilter::None;

    switch (sampler->min_filter) {
    case cgltf_filter_type_nearest_mipmap_nearest:
    case cgltf_filter_type_linear_mipmap_nearest:
        mipmap = MipmapFilter::Nearest;
        break;
    case cgltf_filter_type_nearest_mipmap_linear:
    case cgltf_filter_type_linear_mipmap_linear:
        mipmap = MipmapFilter::Linear;
        break;
    default:
        break;
    }

    TextureSampling result{
        wrap(sampler->wrap_s),
        wrap(sampler->wrap_t),
        mag == TextureFilter::Linear
    };

    if (min != mag) result.minification = min;
    result.mipmap = mipmap;

    return result;
}

struct Attributes {
    const cgltf_accessor* position = nullptr;
    const cgltf_accessor* normal = nullptr;
    const cgltf_accessor* uv = nullptr;
    const cgltf_accessor* color = nullptr;
    const cgltf_accessor* joints = nullptr;
    const cgltf_accessor* weights = nullptr;
};

Attributes attributes(const cgltf_primitive& primitive) {
    Attributes result;
    for (std::size_t i = 0; i < primitive.attributes_count; ++i) {
        const auto& attribute = primitive.attributes[i];
        const cgltf_accessor** target = nullptr;
        switch (attribute.type) {
        case cgltf_attribute_type_position: target = &result.position; break;
        case cgltf_attribute_type_normal: target = &result.normal; break;
        case cgltf_attribute_type_texcoord: target = &result.uv; break;
        case cgltf_attribute_type_color: target = &result.color; break;
        case cgltf_attribute_type_joints: target = &result.joints; break;
        case cgltf_attribute_type_weights: target = &result.weights; break;
        default: interpret(CompileKind::Accessor, "Unsupported GLB vertex attribute");
        }
        if (*target || attribute.index != 0) {
            interpret(CompileKind::Accessor, "GLB has a duplicate attribute or unsupported attribute set");
        }
        *target = attribute.data;
    }
    if (!floats(result.position, cgltf_type_vec3) ||
        (result.normal && !floats(result.normal, cgltf_type_vec3)) ||
        (result.uv && !unitValues(result.uv, cgltf_type_vec2)) ||
        (result.color && !unitValues(result.color, cgltf_type_vec3) && !unitValues(result.color, cgltf_type_vec4))) {
        interpret(CompileKind::Accessor, "GLB primitive has an unsupported position, normal, UV or colour accessor");
    }
    if (bool(result.joints) != bool(result.weights) ||
        (result.joints && (!present(result.joints, cgltf_type_vec4) || result.joints->normalized ||
          (result.joints->component_type != cgltf_component_type_r_8u &&
           result.joints->component_type != cgltf_component_type_r_16u) ||
          !unitValues(result.weights, cgltf_type_vec4)))) {
        interpret(CompileKind::Skin, "GLB skinning requires valid JOINTS_0 and WEIGHTS_0");
    }
    return result;
}

struct Influence {
    Id vertex;
    std::array<cgltf_uint, 4> joints{};
    std::array<double, 4> weights{};
};

Influence readInfluence(const Attributes& attrs, std::size_t index, Id vertex) {
    Influence result{vertex};
    if (!attrs.joints || index >= attrs.joints->count || index >= attrs.weights->count ||
        !cgltf_accessor_read_uint(attrs.joints, index, result.joints.data(), result.joints.size())) {
        interpret(CompileKind::Skin, "Cannot decode GLB joint indices");
    }
    if (attrs.weights->component_type == cgltf_component_type_r_32f) {
        const auto weights = values<4>(*attrs.weights, index, CompileKind::Skin);
        std::ranges::copy(weights, result.weights.begin());
    } else {
        std::array<cgltf_uint, 4> weights{};
        if (!cgltf_accessor_read_uint(attrs.weights, index, weights.data(), weights.size())) {
            interpret(CompileKind::Skin, "Cannot decode normalized GLB weights");
        }
        const auto denominator = attrs.weights->component_type == cgltf_component_type_r_8u ? 255.0 : 65535.0;
        for (std::size_t i = 0; i < weights.size(); ++i) {
            result.weights[i] = weights[i] / denominator;
        }
    }
    return result;
}

struct ImportedMesh {
    Id id;
    std::vector<Influence> influences;
    std::size_t vertexCount;
};

struct SceneImport {
    const cgltf_data& source;
    ModelDocument document;
    std::map<const cgltf_node*, Id> nodes;
    std::map<const cgltf_mesh*, ImportedMesh> meshes;
    std::map<const cgltf_material*, Id> materials;
    std::map<std::pair<const cgltf_texture*, std::optional<assets::image::TextureId>>, Id> textures;
    std::map<const cgltf_skin*, Id> skeletons;
    std::map<std::pair<Id, const cgltf_skin*>, Id> skins;

    Id addTexture(const cgltf_texture_view& view, std::optional<assets::image::TextureId> native) {
        const auto& image = *view.texture;
        if (view.texcoord != 0 || view.has_transform || !image.image || image.extensions_count) {
            interpret(CompileKind::Texture, "GLB texture requires an unextended TEXCOORD_0 image");
        }
        auto [entry, added] = textures.try_emplace({&image, native}, 0);
        if (added) {
            entry->second = document.allocateId();
            Texture texture{.id = entry->second, .name = name(image.name), .sampling = sampling(image.sampler, native.has_value())};
            if (native) {
                texture.source = *native;
            } else {
                texture.source = embeddedImage(*image.image);
            }
            document.textures.push_back(std::move(texture));
        }
        return entry->second;
    }

    std::optional<Id> addMaterial(const cgltf_material* input) {
        if (!input) {
            return std::nullopt;
        }
        auto [entry, added] = materials.try_emplace(input, 0);
        if (added) {
            const auto& pbr = input->pbr_metallic_roughness;
            if (input->extensions_count || input->occlusion_texture.texture ||
                input->emissive_texture.texture || pbr.metallic_roughness_texture.texture) {
                interpret(CompileKind::Material, "GLB material uses unsupported maps or extensions");
            }
            entry->second = document.allocateId();
            Material material{.id = entry->second, .name = name(input->name),
                .color = {pbr.base_color_factor[0], pbr.base_color_factor[1], pbr.base_color_factor[2]},
                .opacity = pbr.base_color_factor[3], .metallic = pbr.metallic_factor,
                .roughness = pbr.roughness_factor,
                .emissive = {input->emissive_factor[0], input->emissive_factor[1], input->emissive_factor[2]},
                .shading = input->unlit ? Shading::Unlit : Shading::Smooth, .alphaCutoff = input->alpha_cutoff,
                .doubleSided = input->double_sided != 0};
            switch (input->alpha_mode) {
            case cgltf_alpha_mode_mask: material.opacityMode = OpacityMode::Mask; break;
            case cgltf_alpha_mode_blend: material.opacityMode = OpacityMode::Blend; break;
            default: material.opacityMode = OpacityMode::Opaque; break;
            }
            if (pbr.base_color_texture.texture) {
                material.baseColorTexture = addTexture(pbr.base_color_texture, nativeTexture(*input));
            }
            if (input->normal_texture.texture) {
                if (input->normal_texture.scale != 1) {
                    interpret(CompileKind::Material, "GLB normal textures with a nondefault scale are unsupported");
                }
                material.normalTexture = addTexture(input->normal_texture, std::nullopt);
            }
            document.materials.push_back(std::move(material));
        }
        return entry->second;
    }

    const ImportedMesh& addMesh(const cgltf_mesh& input) {
        if (const auto found = meshes.find(&input); found != meshes.end()) {
            return found->second;
        }
        if (!input.primitives_count || input.weights_count || input.extensions_count) {
            interpret(CompileKind::Primitive, "GLB mesh has no ordinary primitives or uses morphs or extensions");
        }
        Mesh mesh{.id = document.allocateId(), .name = name(input.name)};
        ImportedMesh imported{.id = mesh.id};
        std::map<std::tuple<const cgltf_accessor*, const cgltf_accessor*, const cgltf_accessor*>, std::size_t> ranges;
        for (std::size_t i = 0; i < input.primitives_count; ++i) {
            const auto& primitive = input.primitives[i];
            if (primitive.type != cgltf_primitive_type_triangles || primitive.targets_count ||
                primitive.has_draco_mesh_compression || primitive.extensions_count || primitive.mappings_count) {
                interpret(CompileKind::Primitive, "GLB requires ordinary triangle primitives");
            }
            const auto attrs = attributes(primitive);
            const auto* indices = primitive.indices;
            if (indices && (!present(indices, cgltf_type_scalar) || indices->normalized ||
                (indices->component_type != cgltf_component_type_r_8u &&
                 indices->component_type != cgltf_component_type_r_16u &&
                 indices->component_type != cgltf_component_type_r_32u))) {
                interpret(CompileKind::Index, "GLB triangle indices require dense unsigned scalars");
            }
            const auto count = indices ? indices->count : attrs.position->count;
            if (count == 0 || count % 3 != 0) {
                interpret(CompileKind::Index, "GLB triangle index count must be a positive multiple of three");
            }
            const auto [range, inserted] = ranges.try_emplace({attrs.position, attrs.joints, attrs.weights}, mesh.vertices.size());
            if (inserted) {
                for (std::size_t n = 0; n < attrs.position->count; ++n) {
                    const auto p = values<3>(*attrs.position, n, CompileKind::Coordinate);
                    const auto id = document.allocateId();
                    mesh.vertices.push_back({id, {p[0], p[1], p[2]}});
                    if (attrs.joints) {
                        imported.influences.push_back(readInfluence(attrs, n, id));
                    }
                }
            }
            const auto material = addMaterial(primitive.material);
            for (std::size_t n = 0; n < count; n += 3) {
                Face face{.id = document.allocateId(), .material = material};
                for (std::size_t c = 0; c < 3; ++c) {
                    const auto at = indices ? cgltf_accessor_read_index(indices, n + c) : n + c;
                    if (at >= attrs.position->count) {
                        interpret(CompileKind::Index, "GLB triangle vertex exceeds its position accessor");
                    }
                    Corner corner{.id = document.allocateId(), .vertex = mesh.vertices[range->second + at].id, .edge = 0};
                    if (attrs.uv) {
                        const auto uv = values<2>(*attrs.uv, at, CompileKind::Accessor);
                        corner.uv = math::Vec2{uv[0], uv[1]};
                    }
                    if (attrs.normal) {
                        const auto normal = values<3>(*attrs.normal, at, CompileKind::Accessor);
                        corner.normal = math::Vec3{normal[0], normal[1], normal[2]};
                    }
                    if (attrs.color) {
                        auto color = values<4>(*attrs.color, at, CompileKind::Material);
                        corner.color = math::Vec4{color[0], color[1], color[2],
                            attrs.color->type == cgltf_type_vec3 ? 1.0f : color[3]};
                    }
                    face.corners.push_back(corner);
                }
                mesh.faces.push_back(std::move(face));
            }
        }
        connectFaces(document, mesh);
        imported.vertexCount = mesh.vertices.size();
        document.meshes.push_back(std::move(mesh));
        return meshes.emplace(&input, std::move(imported)).first->second;
    }

    const Skeleton& addSkeleton(const cgltf_skin& sourceSkin) {
        if (const auto existing = skeletons.find(&sourceSkin); existing != skeletons.end()) {
            auto skeleton = std::ranges::find(document.skeletons, existing->second, &Skeleton::id);
            return *skeleton;
        }
        if (!sourceSkin.joints_count || (sourceSkin.inverse_bind_matrices &&
            (!floats(sourceSkin.inverse_bind_matrices, cgltf_type_mat4) ||
             sourceSkin.inverse_bind_matrices->count != sourceSkin.joints_count))) {
            interpret(CompileKind::Skin, "GLB skin has missing joints or invalid inverse bind matrices");
        }
        Skeleton skeleton{.id = document.allocateId(), .name = name(sourceSkin.name)};
        for (std::size_t i = 0; i < sourceSkin.joints_count; ++i) {
            const auto node = nodes.find(sourceSkin.joints[i]);
            if (node == nodes.end()) {
                interpret(CompileKind::Skin, "GLB joint is outside the active scene");
            }
            const auto inverse = sourceSkin.inverse_bind_matrices
                ? matrix(values<16>(*sourceSkin.inverse_bind_matrices, i, CompileKind::Skin)) : math::Mat4::identity();
            skeleton.joints.push_back({document.allocateId(), node->second, name(node->first->name), inverse});
        }
        skeletons.emplace(&sourceSkin, skeleton.id);
        return document.skeletons.emplace_back(std::move(skeleton));
    }

    std::optional<Id> addSkin(const cgltf_skin* sourceSkin, const ImportedMesh& mesh) {
        if (!sourceSkin) {
            if (!mesh.influences.empty()) {
                interpret(CompileKind::Skin, "GLB joint attributes require a skin");
            }
            return std::nullopt;
        }
        auto [entry, added] = skins.try_emplace({mesh.id, sourceSkin}, 0);
        if (!added) {
            return entry->second;
        }
        if (mesh.influences.size() != mesh.vertexCount) {
            interpret(CompileKind::Skin, "GLB skin does not describe every mesh vertex");
        }
        const auto& skeleton = addSkeleton(*sourceSkin);
        Skin skin{.id = document.allocateId(), .mesh = mesh.id, .skeleton = skeleton.id};
        for (const auto& influence : mesh.influences) {
            for (std::size_t i = 0; i < influence.joints.size(); ++i) {
                if (influence.joints[i] >= skeleton.joints.size()) {
                    interpret(CompileKind::Skin, "GLB vertex references an out-of-range joint");
                }
                if (influence.weights[i] != 0) {
                    skin.weights.push_back({influence.vertex, skeleton.joints[influence.joints[i]].id, influence.weights[i]});
                }
            }
        }
        entry->second = skin.id;
        document.skins.push_back(std::move(skin));
        return entry->second;
    }

    void addAnimations() {
        for (std::size_t i = 0; i < source.animations_count; ++i) {
            const auto& input = source.animations[i];
            AnimationClip animation{.id = document.allocateId(), .name = name(input.name)};
            for (std::size_t c = 0; c < input.channels_count; ++c) {
                const auto& channel = input.channels[c];
                const auto node = nodes.find(channel.target_node);
                if (node == nodes.end() || !channel.sampler) {
                    interpret(CompileKind::Scene, "GLB animation targets a node outside the active scene");
                }
                const auto& sampler = *channel.sampler;
                Track track{.node = node->second};
                switch (channel.target_path) {
                case cgltf_animation_path_type_translation: track.property = TrackProperty::Translation; break;
                case cgltf_animation_path_type_rotation: track.property = TrackProperty::Rotation; break;
                case cgltf_animation_path_type_scale: track.property = TrackProperty::Scale; break;
                default: interpret(CompileKind::Scene, "GLB animation uses unsupported morph weights");
                }
                switch (sampler.interpolation) {
                case cgltf_interpolation_type_step: track.interpolation = Interpolation::Step; break;
                case cgltf_interpolation_type_cubic_spline: track.interpolation = Interpolation::Cubic; break;
                default: track.interpolation = Interpolation::Linear; break;
                }
                const auto shape = track.property == TrackProperty::Rotation ? cgltf_type_vec4 : cgltf_type_vec3;
                const std::size_t stride = track.interpolation == Interpolation::Cubic ? 3 : 1;
                if (!floats(sampler.input, cgltf_type_scalar) || !floats(sampler.output, shape) ||
                    sampler.output->count % stride || sampler.output->count / stride != sampler.input->count) {
                    interpret(CompileKind::Scene, "GLB animation has inconsistent keyframe accessors");
                }
                const auto read = [&](std::size_t position) {
                    const auto value = values<4>(*sampler.output, position, CompileKind::Scene);
                    return math::Vec4{value[0], value[1], value[2], value[3]};
                };
                for (std::size_t k = 0; k < sampler.input->count; ++k) {
                    Keyframe key{.time = values<1>(*sampler.input, k, CompileKind::Scene)[0]};
                    if (stride == 3) {
                        key.inTangent = read(k * stride);
                        key.outTangent = read(k * stride + 2);
                    }
                    key.value = read(k * stride + (stride == 3 ? 1 : 0));
                    track.keys.push_back(key);
                }
                animation.tracks.push_back(std::move(track));
            }
            document.animations.push_back(std::move(animation));
        }
    }

    ModelDocument read() {
        const auto* scene = source.scene ? source.scene : source.scenes_count == 1 ? source.scenes : nullptr;
        if (!scene || std::ranges::any_of(std::span(source.extensions_required, source.extensions_required_count),
            [](const char* extension) { return std::string_view(extension) != "KHR_materials_unlit"; })) {
            interpret(CompileKind::Scene, "GLB requires an active scene and supported required extensions");
        }
        std::vector<const cgltf_node*> ordered;
        std::vector<const cgltf_node*> pending;
        for (std::size_t i = scene->nodes_count; i > 0; --i) {
            pending.push_back(scene->nodes[i - 1]);
        }
        while (!pending.empty()) {
            const auto* node = pending.back();
            pending.pop_back();
            if (!nodes.try_emplace(node, document.allocateId()).second) {
                interpret(CompileKind::Scene, "GLB active scene repeats a node");
            }
            ordered.push_back(node);
            for (std::size_t i = node->children_count; i > 0; --i) {
                pending.push_back(node->children[i - 1]);
            }
        }
        for (const auto* input : ordered) {
            if (input->weights_count || input->has_mesh_gpu_instancing || input->extensions_count ||
                input->camera || input->light) {
                interpret(CompileKind::Scene, "GLB node requires unsupported morphs, instancing, lights or cameras");
            }
            Node node{.id = nodes.at(input), .name = name(input->name), .transform = nodeTransform(*input)};
            if (input->parent) {
                const auto parent = nodes.find(input->parent);
                if (parent == nodes.end()) {
                    interpret(CompileKind::Scene, "GLB node parent is outside the active scene");
                }
                node.parent = parent->second;
            }
            if (input->mesh) {
                const auto& mesh = addMesh(*input->mesh);
                node.mesh = mesh.id;
                node.skin = addSkin(input->skin, mesh);
            }
            document.nodes.push_back(std::move(node));
        }
        addAnimations();
        document.validate();
        return std::move(document);
    }
};

}

ModelDocument GlbReader::read(std::span<const std::uint8_t> bytes) const {
    const auto chunks = split(bytes);
    if (chunks.json.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
        fail(Kind::Bounds, "GLB JSON exceeds the parser's supported size");
    }
    validateJson(chunks.json);

    cgltf_options options{};
    options.type = cgltf_file_type_gltf;
    cgltf_data* parsed = nullptr;
    if (cgltf_parse(&options, chunks.json.data(), chunks.json.size(), &parsed) != cgltf_result_success) {
        fail(Kind::Structure, "Could not decode GLB structures");
    }
    const std::unique_ptr<cgltf_data, decltype(&cgltf_free)> graph(parsed, &cgltf_free);
    validate(*graph, chunks.binary);
    if (!chunks.binary.empty()) {
        graph->buffers[0].data = const_cast<std::uint8_t*>(chunks.binary.data());
    }
    return SceneImport{.source = *graph}.read();
}

ModelDocument GlbReader::read(const std::filesystem::path& path) const {
    return read(detail::readModelFile(path));
}

}
