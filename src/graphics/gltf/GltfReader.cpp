#include "GltfReader.h"

#include <algorithm>
#include <charconv>
#include <fstream>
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

namespace eld::graphics {
namespace {

using Kind = GltfReadErrorKind;
using Bytes = std::span<const std::uint8_t>;

[[noreturn]] void fail(Kind kind, const std::string& context) {
    throw GltfReadError(kind, context);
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

}

GltfDocument::GltfDocument(std::shared_ptr<const cgltf_data> data)
    : data_(std::move(data)) {}

GltfDocument GltfReader::read(std::span<const std::uint8_t> bytes) const {
    split(bytes);
    return readBytes({bytes.begin(), bytes.end()});
}

GltfDocument GltfReader::read(const std::filesystem::path& path) const {
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    const auto size = input.tellg();
    if (size < 0 || size > std::numeric_limits<int>::max()) {
        fail(Kind::Io, "Could not open a supported GLB file at " + path.string());
    }
    input.seekg(0);
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
    if (!input.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()))) {
        fail(Kind::Io, "Could not read GLB bytes at " + path.string());
    }
    return readBytes(std::move(bytes));
}

GltfDocument GltfReader::readBytes(std::vector<std::uint8_t> bytes) const {
    auto storage = std::make_shared<std::vector<std::uint8_t>>(std::move(bytes));
    const auto chunks = split(*storage);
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
    auto graph = std::shared_ptr<cgltf_data>(parsed, [storage = std::move(storage)](cgltf_data* data) {
        cgltf_free(data);
    });
    validate(*graph, chunks.binary);
    graph->file_type = cgltf_file_type_glb;
    graph->bin = chunks.binary.data();
    graph->bin_size = chunks.binary.size();
    if (!chunks.binary.empty()) {
        graph->buffers[0].data = const_cast<std::uint8_t*>(chunks.binary.data());
    }
    return GltfDocument(std::move(graph));
}

}
