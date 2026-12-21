#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "archive/ArchiveHashes.h"
#include "archive/ArchiveWriter.h"
#include "cache/Cache.h"
#include "graphics/model/format/GlbReader.h"
#include "graphics/model/format/ObjReader.h"
#include "graphics/model/format/ObjWriter.h"
#include "graphics/image/PngWriter.h"
#include "graphics/model/ModelBuilder.h"
#include "graphics/model/ModelCompiler.h"
#include "graphics/model/ModelLibrary.h"
#include "model/ModelDecoder.h"
#include "model/ModelEncoder.h"
#include "render/backend/software/SoftwareRenderer.h"
#include "image/texture/TextureStore.h"

namespace {

using Bytes = std::vector<std::uint8_t>;
using eld::graphics::GlbReader;
using eld::graphics::ObjReader;
using eld::graphics::ModelReadError;
using eld::graphics::ModelReadErrorKind;
using eld::graphics::ModelCompileError;
using eld::graphics::ModelCompileErrorKind;
using eld::graphics::ModelCompiler;
using eld::graphics::ModelDocument;
using eld::graphics::ObjWriter;
using eld::graphics::ModelCompileOptions;
using eld::assets::model::Model;

void little32(Bytes& bytes, std::uint32_t value) {
    for (int offset = 0; offset < 32; offset += 8) {
        bytes.push_back(static_cast<std::uint8_t>(value >> offset));
    }
}

Bytes glb(std::string json, Bytes data = {}) {
    while (json.size() % 4) {
        json += ' ';
    }
    if (!data.empty()) {
        while (data.size() % 4) {
            data.push_back(0);
        }
    }
    Bytes bytes;
    little32(bytes, 0x46546c67);
    little32(bytes, 2);
    little32(bytes, static_cast<std::uint32_t>(20 + json.size() + (data.empty() ? 0 : 8 + data.size())));
    little32(bytes, static_cast<std::uint32_t>(json.size()));
    little32(bytes, 0x4e4f534a);
    bytes.insert(bytes.end(), json.begin(), json.end());
    if (!data.empty()) {
        little32(bytes, static_cast<std::uint32_t>(data.size()));
        little32(bytes, 0x004e4942);
        bytes.insert(bytes.end(), data.begin(), data.end());
    }
    return bytes;
}

std::string elements(const std::vector<std::string>& entries) {
    std::string out = "[";
    for (const auto& entry : entries) {
        if (out.size() > 1) {
            out += ',';
        }
        out += entry;
    }
    return out + ']';
}

struct Fixture {
    Bytes binary;
    std::vector<std::string> views;
    std::vector<std::string> accessors;
    std::vector<std::string> primitives;
    std::string nodes = R"([{"mesh":0}])";
    std::string roots = "0";
    std::string extras;

    int append(Bytes bytes, std::string_view type, int component, std::size_t count, int stride = 0) {
        while (binary.size() % 4) {
            binary.push_back(0);
        }
        auto view = "{\"buffer\":0,\"byteOffset\":" + std::to_string(binary.size()) +
                    ",\"byteLength\":" + std::to_string(bytes.size());
        if (stride) {
            view += ",\"byteStride\":" + std::to_string(stride);
        }
        views.push_back(view + '}');
        binary.insert(binary.end(), bytes.begin(), bytes.end());
        accessors.push_back("{\"bufferView\":" + std::to_string(views.size() - 1) +
            ",\"componentType\":" + std::to_string(component) + ",\"count\":" + std::to_string(count) +
            ",\"type\":\"" + std::string(type) + "\"}");
        return static_cast<int>(accessors.size() - 1);
    }

    int floats(std::initializer_list<float> values, std::string_view type, std::size_t count, int stride = 0) {
        Bytes bytes;
        for (const auto value : values) {
            little32(bytes, std::bit_cast<std::uint32_t>(value));
        }
        return append(std::move(bytes), type, 5126, count, stride);
    }

    Bytes bytes() const {
        return glb(R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[)" + roots +
            "]}],\"nodes\":" + nodes + ",\"meshes\":[{\"primitives\":" + elements(primitives) +
            "}],\"buffers\":[{\"byteLength\":" + std::to_string(binary.size()) +
            "}],\"bufferViews\":" + elements(views) + ",\"accessors\":" + elements(accessors) + extras + '}', binary);
    }
};

Fixture triangle(bool indexed = true, float x = 4.0f) {
    Fixture outcome;
    outcome.floats({0, 0, 0, x, 0, 0, 0, 4, 0}, "VEC3", 3);
    if (indexed) {
        outcome.append({0, 1, 2}, "SCALAR", 5121, 3);
        outcome.primitives = {R"({"attributes":{"POSITION":0},"indices":1})"};
    } else {
        outcome.primitives = {R"({"attributes":{"POSITION":0}})"};
    }
    return outcome;
}

ModelCompileOptions bindings(const ModelDocument& document, const eld::assets::image::TextureStore* store) {
    ModelCompileOptions options{.quantizeColor = true, .quantizeAlpha = true, .dropNonNativeAttributes = true};
    if (store) {
        for (const auto& texture : document.textures) {
            const auto* id = std::get_if<eld::assets::image::TextureId>(&texture.source);
            if (id && store->contains(*id)) {
                options.textures.emplace(texture.id, eld::graphics::NativeTextureBinding{*id, true});
            }
        }
    }
    return options;
}

Model compile(const Fixture& fixture, const eld::assets::image::TextureStore* store = nullptr) {
    const auto document = GlbReader{}.read(fixture.bytes());
    const auto model = ModelCompiler{}.compile(document, bindings(document, store));
    const auto native = eld::assets::model::ModelEncoder{}.encode(model);
    CHECK(eld::assets::model::ModelDecoder{}.decode(native) == model);
    CHECK(ModelCompiler{}.compile(document, bindings(document, store)) == model);
    return model;
}

void rejectedRead(const Bytes& bytes, ModelReadErrorKind kind) {
    try {
        GlbReader{}.read(bytes);
        FAIL("Expected GLB read rejection");
    } catch (const ModelReadError& error) {
        CHECK(error.kind() == kind);
    }
}

void rejectedCompile(const Fixture& fixture, ModelCompileErrorKind kind, const eld::assets::image::TextureStore* store = nullptr) {
    try {
        const auto document = GlbReader{}.read(fixture.bytes());
        ModelCompiler{}.compile(document, bindings(document, store));
        FAIL("Expected model compilation rejection");
    } catch (const ModelCompileError& error) {
        CHECK(error.kind() == kind);
    }
}

struct CacheFixture {
    CacheFixture() {
        auto name = (std::filesystem::temp_directory_path() / "eldoria-gltf-cache-XXXXXX").string();
        const auto* path = ::mkdtemp(name.data());
        REQUIRE(path);
        root = path;
        REQUIRE(std::ofstream(root / ".asset-pipeline-copy"));
        REQUIRE(std::ofstream(root / "main_file_cache.dat", std::ios::binary));
        for (int i = 0; i < 5; ++i) {
            REQUIRE(std::ofstream(root / ("main_file_cache.idx" + std::to_string(i)), std::ios::binary));
        }
        auto configs = eld::cache::Cache(root).open(eld::cache::IndexId::Config);
        using eld::archive::ArchiveWriter;
        using eld::archive::hashName;
        constexpr auto Raw = eld::binary::CompressionType::None;
        for (int i = 0; i < 5; ++i) {
            REQUIRE(configs.create({{0}, Raw}) == i);
        }
        const ArchiveWriter metadata({
            {hashName("model_version"), {}}, {hashName("model_crc"), {}}, {hashName("model_index"), {}}
        });
        REQUIRE(configs.create({metadata.serialize(), Raw}) == 5);

        // One opaque 1-by-1 indexed native texture.
        const ArchiveWriter textures({
            {hashName("index.dat"), {0, 1, 0, 1, 2, 255, 255, 255, 0, 0, 0, 1, 0, 1, 0}},
            {hashName("0.dat"), {0, 0, 1}}
        });
        REQUIRE(configs.create({textures.serialize(), Raw}) == 6);
    }

    ~CacheFixture() {
        std::error_code ignored;
        std::filesystem::remove_all(root, ignored);
    }

    std::filesystem::path root;
};

void addTexture(Fixture& fixture, std::initializer_list<float> uv, std::uint16_t native = 0) {
    const auto index = fixture.floats(uv, "VEC2", uv.size() / 2);
    fixture.primitives = {
        R"({"attributes":{"POSITION":0,"TEXCOORD_0":)" + std::to_string(index) + R"(},"material":0})"
    };
    fixture.extras = R"(,"images":[{"uri":"data:image/png;base64,AA=="}],"textures":[{"source":0}],)"
        R"("materials":[{"extras":{"eldoriaTextureId":)" + std::to_string(native) +
        R"(},"pbrMetallicRoughness":{"baseColorTexture":{"index":0}}}])";
}

}

TEST_CASE("GLB reader validates container, JSON, buffers and typed accessors", "[gltf]") {
    const auto fixture = triangle();
    const auto original = fixture.bytes();
    const auto document = GlbReader{}.read(original);
    REQUIRE(document.meshes.size() == 1);
    CHECK(document.meshes.front().vertices.size() == 3);
    CHECK(document.meshes.front().faces.size() == 1);
    SECTION("truncated header") {
        rejectedRead(Bytes(original.begin(), original.begin() + 10), ModelReadErrorKind::Header);
    }
    SECTION("declared size") {
        auto bytes = original;
        bytes.push_back(0);
        rejectedRead(bytes, ModelReadErrorKind::Header);
    }
    SECTION("chunk header and alignment") {
        auto bytes = original;
        bytes[12] |= 1;
        rejectedRead(bytes, ModelReadErrorKind::Chunk);
        bytes = original;
        bytes[16] = 0;
        rejectedRead(bytes, ModelReadErrorKind::Chunk);
    }
    SECTION("JSON syntax and missing asset") {
        rejectedRead(glb(R"({"asset":{"version":"2.0",}})"), ModelReadErrorKind::Json);
        rejectedRead(glb(R"({"asset":{"version":2}})"), ModelReadErrorKind::Structure);
    }
    SECTION("missing binary data") {
        rejectedRead(glb(R"({"asset":{"version":"2.0"},"buffers":[{"byteLength":8}]})"), ModelReadErrorKind::Bounds);
    }
    SECTION("out of range buffer view and accessor") {
        auto invalid = fixture;
        invalid.views[0] = R"({"buffer":0,"byteOffset":4,"byteLength":256})";
        rejectedRead(invalid.bytes(), ModelReadErrorKind::Bounds);
        invalid = fixture;
        invalid.accessors[0] = R"({"bufferView":0,"count":4,"componentType":5126,"type":"VEC3"})";
        rejectedRead(invalid.bytes(), ModelReadErrorKind::Bounds);
    }
    SECTION("invalid stride and component type") {
        auto invalid = fixture;
        invalid.views[0] = R"({"buffer":0,"byteLength":36,"byteStride":13})";
        rejectedRead(invalid.bytes(), ModelReadErrorKind::Bounds);
        invalid = fixture;
        invalid.accessors[0] = R"({"bufferView":0,"count":3,"componentType":5127,"type":"VEC3"})";
        rejectedRead(invalid.bytes(), ModelReadErrorKind::Structure);
    }
    SECTION("integers too large for structural arithmetic") {
        auto invalid = fixture;
        invalid.accessors[0] = R"({"bufferView":0,"count":18446744073709551615,"componentType":5126,"type":"VEC3"})";
        rejectedRead(invalid.bytes(), ModelReadErrorKind::Bounds);
        invalid = fixture;
        invalid.views[0] = R"({"buffer":0,"byteOffset":4294967296,"byteLength":36})";
        rejectedRead(invalid.bytes(), ModelReadErrorKind::Bounds);
    }
    SECTION("external URI and references") {
        rejectedRead(glb(R"({"asset":{"version":"2.0"},"buffers":[{"byteLength":8,"uri":"https://example.invalid/asset.bin"}]})"),
                     ModelReadErrorKind::ExternalUri);
        auto invalid = fixture;
        invalid.primitives[0] = R"({"attributes":{"POSITION":999}})";
        rejectedRead(invalid.bytes(), ModelReadErrorKind::Structure);
    }
}

TEST_CASE("GLB compiler preserves indexed geometry, scene transforms, materials and native colour", "[gltf][model]") {
    SECTION("minimal indexed and nonindexed triangles match") {
        const auto indexed = compile(triangle());
        CHECK(indexed == compile(triangle(false)));
        REQUIRE(indexed.faces.size() == 1);
        CHECK(indexed.faces[0].color == 127);
        CHECK(indexed.vertices[2].y == -4);
        CHECK(indexed.faces[0].renderType == 0);
        CHECK(indexed.faces[0].priority == 0);
    }
    SECTION("strided positions and shared vertices across material primitives") {
        Fixture fixture;
        fixture.floats({0, 0, 0, 99, 4, 0, 0, 99, 0, 4, 0, 99}, "VEC3", 3, 16);
        fixture.append({0, 1, 2}, "SCALAR", 5121, 3);
        fixture.primitives = {R"({"attributes":{"POSITION":0},"indices":1,"material":0})",
                              R"({"attributes":{"POSITION":0},"indices":1,"material":1})"};
        fixture.extras = R"(,"materials":[{"pbrMetallicRoughness":{"baseColorFactor":[1,0,0,1]}},
                {"alphaMode":"BLEND","pbrMetallicRoughness":{"baseColorFactor":[0,1,0,0.5]}}])";
        auto model = compile(fixture);
        REQUIRE(model.vertices.size() == 3);
        REQUIRE(model.faces.size() == 2);
        CHECK(model.faces[0].color == ((7 << 7) | 64));
        CHECK(model.faces[1].color == ((21 << 10) | (7 << 7) | 64));
        CHECK(model.faces[0].alpha == 0);
        CHECK(model.faces[1].alpha == 128);

        const CacheFixture cache;
        const eld::assets::image::TextureStore source(eld::cache::Cache(cache.root));
        eld::graphics::TextureLibrary textures(source);
        const auto rendered = eld::graphics::ModelBuilder(textures).build(model);
        REQUIRE(rendered->bounds);
        REQUIRE(rendered->meshes.size() == 1);
        CHECK((rendered->meshes[0].sourceFaceIds == std::vector<std::uint32_t>{0,1}));
        CHECK(rendered->bounds->maximum.x == 4);
        CHECK(rendered->bounds->maximum.y == 4);
        CHECK(rendered->meshes[0].vertices[0].normal.z == 1.0f);
        CHECK(rendered->meshes[0].vertices[3].color.w == Catch::Approx(127.0 / 255.0));
        CHECK(rendered->materials[0].alphaMode == eld::render::AlphaMode::Opaque);
        CHECK(rendered->materials[1].alphaMode == eld::render::AlphaMode::Blended);
    }
    SECTION("parent translation and child rotation and scale") {
        auto fixture = triangle();
        fixture.nodes = R"([{"translation":[10,5,2],"children":[1]},
              {"mesh":0,"rotation":[0,0,0.70710678,0.70710678],"scale":[2,3,1]}])";
        const auto model = compile(fixture);
        CHECK(model.vertices[0] == (eld::assets::model::Vertex{10, -5, 2, {}}));
        CHECK(model.vertices[1] == (eld::assets::model::Vertex{10, -13, 2, {}}));
        CHECK(model.vertices[2] == (eld::assets::model::Vertex{-2, -5, 2, {}}));
    }
    SECTION("matrix with reflection adjusts the triangle winding") {
        auto fixture = triangle();
        fixture.nodes = R"([{"mesh":0,"matrix":[-1,0,0,0,0,2,0,0,0,0,1,0,2,3,4,1]}])";
        const auto model = compile(fixture);
        CHECK(model.vertices[1].x == -2);
        CHECK(model.vertices[2].y == -11);
        CHECK(model.faces[0].b == 2);
        CHECK(model.faces[0].c == 1);
    }
    SECTION("flat vertex colour and alpha extremes") {
        auto fixture = triangle(false);
        fixture.floats({1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0}, "VEC4", 3);
        fixture.primitives = {R"({"attributes":{"POSITION":0,"COLOR_0":1},"material":0})"};
        fixture.extras = R"(,"materials":[{"alphaMode":"BLEND"}])";
        CHECK(compile(fixture).faces[0].alpha == 255);
    }
}

TEST_CASE("GLB compiler resolves native UV mappings, textures and mapping reuse", "[gltf][model]") {
    const CacheFixture fixtureCache;
    const eld::cache::Cache cache(fixtureCache.root);
    const eld::assets::image::TextureStore store(cache);
    const auto* compiler = &store;
    auto fixture = triangle(false);
    addTexture(fixture, {0, 0, 1, 0, 0, 1});
    SECTION("canonical UV basis is reused across faces") {
        fixture.primitives.push_back(fixture.primitives.front());
        const auto model = compile(fixture, compiler);
        REQUIRE(model.textureMappings.size() == 1);
        CHECK(model.textureMappings[0] == (eld::assets::model::TextureMapping{0, 1, 2}));
        REQUIRE(model.faces.size() == 2);
        CHECK(model.faces[0].textureId == 0);
        CHECK(model.faces[1].textureMappingIndex == 0);
        eld::graphics::TextureLibrary textures(store);
        const auto result = eld::graphics::ModelBuilder(textures).build(model);
        CHECK(result->materials[0].texture == textures.get(0));
        CHECK(result->meshes[0].vertices[1].uv.x == 1.0f);
        CHECK(result->meshes[0].vertices[2].uv.y == 1.0f);
    }
    SECTION("matching positions in different accessors share a mapping") {
        fixture.floats({0, 0, 0, 4, 0, 0, 0, 4, 0}, "VEC3", 3);
        fixture.primitives.push_back(R"({"attributes":{"POSITION":2,"TEXCOORD_0":1},"material":0})");
        const auto model = compile(fixture, compiler);
        CHECK(model.vertices.size() == 6);
        CHECK(model.textureMappings.size() == 1);
        CHECK(model.faces[1].textureMappingIndex == model.faces[0].textureMappingIndex);
    }
    SECTION("integer affine inverse can add helper points") {
        fixture = triangle(false);
        addTexture(fixture, {0.25f, 0, 1.25f, 0, 0.25f, 1});
        const auto model = compile(fixture, compiler);
        REQUIRE(model.vertices.size() == 6);
        CHECK(model.vertices[model.textureMappings[0].originVertex].x == -1);
    }
    SECTION("fractional affine basis") {
        fixture = triangle(false);
        addTexture(fixture, {0.125f, 0, 1.125f, 0, 0.125f, 1});
        rejectedCompile(fixture, ModelCompileErrorKind::Texture, compiler);

        const auto document = GlbReader{}.read(fixture.bytes());
        auto options = bindings(document, compiler);

        options.maxUvError = 0.01;
        CHECK_THROWS_AS(
            ModelCompiler{}.compile(document, options),
            ModelCompileError);

        options.maxUvError = 0.13;
        const auto native = ModelCompiler{}.compile(document, options);

        REQUIRE(native.faces.size() == 1);
        REQUIRE(native.textureMappings.size() == 1);
        CHECK(native.faces.front().textureId == 0);

        CHECK(eld::assets::model::ModelDecoder{}.decode(
            eld::assets::model::ModelEncoder{}.encode(native)) == native);

        CHECK(ModelCompiler{}.compile(document, options) == native);

        options.maxUvError = -1;
        CHECK_THROWS_AS(
            ModelCompiler{}.compile(document, options),
            ModelCompileError);
    }
    SECTION("native sampler conversion requires explicit permission") {
        auto document = GlbReader{}.read(fixture.bytes());
        document.textures.front().sampling.mipmap =
            eld::render::MipmapFilter::Linear;

        auto options = bindings(document, compiler);

        CHECK_THROWS_AS(
            ModelCompiler{}.compile(document, options),
            ModelCompileError);

        options.normalizeTextureSampling = true;

        const auto native = ModelCompiler{}.compile(document, options);
        REQUIRE(native.faces.size() == 1);
        CHECK(native.faces.front().textureId == 0);

        CHECK(document.textures.front().sampling.mipmap ==
            eld::render::MipmapFilter::Linear);
    }
    SECTION("missing native texture") {
        fixture = triangle(false);
        addTexture(fixture, {0, 0, 1, 0, 0, 1}, 500);
        rejectedCompile(fixture, ModelCompileErrorKind::Texture, compiler);
    }
    SECTION("missing UV and multiple UV sets") {
        fixture.primitives[0] = R"({"attributes":{"POSITION":0},"material":0})";
        rejectedCompile(fixture, ModelCompileErrorKind::Texture, compiler);
        fixture.primitives[0] = R"({"attributes":{"POSITION":0,"TEXCOORD_0":1,"TEXCOORD_1":1},"material":0})";
        rejectedCompile(fixture, ModelCompileErrorKind::Accessor, compiler);
    }
    SECTION("65 distinct texture maps exceed the face mapping index") {
        fixture.primitives.clear();
        for (int map = 0; map < 65; ++map) {
            const auto u = map * 0.25f;
            const auto index = fixture.floats({u, 0, u + 1, 0, u, 1}, "VEC2", 3);
            fixture.primitives.push_back(R"({"attributes":{"POSITION":0,"TEXCOORD_0":)" +
                                         std::to_string(index) + R"(},"material":0})");
        }
        rejectedCompile(fixture, ModelCompileErrorKind::NativeLimit, compiler);
    }
}

TEST_CASE("GLB compiler accepts one exact native group and rejects blended or invalid skinning", "[gltf][model]") {
    auto fixture = triangle(false);
    fixture.nodes = R"([{"mesh":0,"skin":0,"children":[1,2,3]},{},{},{}])";
    fixture.extras = R"(,"skins":[{"joints":[1,2,3]}])";
    fixture.append({2, 0, 0, 0, 2, 0, 0, 0, 2, 0, 0, 0}, "VEC4", 5121, 3);
    fixture.floats({1,0,0,0, 1,0,0,0, 1,0,0,0}, "VEC4", 3);
    fixture.primitives = {R"({"attributes":{"POSITION":0,"JOINTS_0":1,"WEIGHTS_0":2}})"};
    SECTION("assign joint ordinal") {
        const auto model = compile(fixture);
        CHECK(model.vertices[0].skin == 2);
        CHECK(model.vertices[1].skin == 2);
        CHECK(model.vertices[2].skin == 2);
    }
    SECTION("normalized repeated influences sum to one effective joint") {
        fixture.append({2,2,0,0, 2,2,0,0, 2,2,0,0}, "VEC4", 5121, 3);
        const auto normalized = fixture.append({128,127,0,0, 255,0,0,0, 0,255,0,0}, "VEC4", 5121, 3);
        fixture.accessors[normalized].insert(fixture.accessors[normalized].size() - 1, R"(,"normalized":true)");
        fixture.primitives = {R"({"attributes":{"POSITION":0,"JOINTS_0":3,"WEIGHTS_0":4}})"};
        const auto model = compile(fixture);
        CHECK(model.vertices[0].skin == 2);
        CHECK(model.vertices[1].skin == 2);
        CHECK(model.vertices[2].skin == 2);
    }
    SECTION("blended weights") {
        fixture.floats({0.5f,0.5f,0,0, 1,0,0,0, 1,0,0,0}, "VEC4", 3);
        fixture.primitives = {R"({"attributes":{"POSITION":0,"JOINTS_0":1,"WEIGHTS_0":3}})"};
        rejectedCompile(fixture, ModelCompileErrorKind::Skin);
    }
    SECTION("bind pose cannot silently alter the mesh") {
        fixture.nodes = R"([{"mesh":0,"skin":0,"children":[1,2,3]},{},{},{"translation":[1,0,0]}])";
        rejectedCompile(fixture, ModelCompileErrorKind::Skin);
    }
}

TEST_CASE("GLB compiler rejects unsupported geometry instead of changing it", "[gltf][model]") {
    SECTION("primitive modes and missing position") {
        auto data = triangle();
        data.primitives = {R"({"attributes":{"POSITION":0},"indices":1,"mode":5})"};
        rejectedCompile(data, ModelCompileErrorKind::Primitive);
        data = triangle();
        data.primitives = {R"({"attributes":{"NORMAL":0},"indices":1})"};
        rejectedCompile(data, ModelCompileErrorKind::Accessor);
    }
    SECTION("index out of range") {
        auto data = triangle();
        data.binary.back() = 3;
        rejectedCompile(data, ModelCompileErrorKind::Index);
    }
    SECTION("degenerate and malformed coordinates") {
        rejectedCompile(triangle(false, 0), ModelCompileErrorKind::Primitive);
        rejectedCompile(triangle(false, std::numeric_limits<float>::quiet_NaN()), ModelCompileErrorKind::Coordinate);
        rejectedCompile(triangle(false, std::numeric_limits<float>::infinity()), ModelCompileErrorKind::Coordinate);
        rejectedCompile(triangle(false, 0.125f), ModelCompileErrorKind::Coordinate);
        rejectedCompile(triangle(false, 1073741824.0f), ModelCompileErrorKind::Coordinate);
        rejectedCompile(triangle(false, 16384.0f), ModelCompileErrorKind::NativeLimit);
    }
    SECTION("fractional transformed positions") {
        auto data = triangle();
        data.nodes = R"([{"mesh":0,"translation":[0.25,0,0]}])";
        rejectedCompile(data, ModelCompileErrorKind::Coordinate);
    }
    SECTION("multiple model roots and native-incompatible materials") {
        auto data = triangle();
        data.nodes = R"([{"mesh":0},{"mesh":0}])";
        data.roots = "0,1";
        CHECK(compile(data).vertices.size() == 6);
        data = triangle(false);
        data.primitives = {R"({"attributes":{"POSITION":0},"material":0})"};
        data.extras = R"(,"materials":[{"pbrMetallicRoughness":{"roughnessFactor":0.2}}])";
        rejectedCompile(data, ModelCompileErrorKind::Material);
        data.extras = R"(,"materials":[{"alphaMode":"MASK"}])";
        rejectedCompile(data, ModelCompileErrorKind::Material);
    }
}

TEST_CASE("GLB authors a native model that cold reads, builds, renders and updates", "[gltf][model][cache]") {
    const CacheFixture fixture;
    const eld::cache::Cache cache(fixture.root);
    const auto glbPath = fixture.root / "authored.glb";
    {
        const auto bytes = triangle().bytes();
        std::ofstream stream(glbPath, std::ios::binary);
        REQUIRE(stream.write(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
    }
    const auto source = ModelCompiler{}.compile(GlbReader{}.read(glbPath), {.quantizeColor = true, .quantizeAlpha = true});
    eld::assets::model::ModelStore models(cache);
    const auto id = models.create(source);
    CHECK(id == 0);
    const eld::cache::Cache opened(fixture.root);
    const eld::assets::model::ModelStore reopened(opened);
    CHECK(*reopened.read(id) == source);
    const eld::assets::image::TextureStore textureStore(opened);
    eld::graphics::TextureLibrary textures(textureStore);
    eld::graphics::ModelLibrary modelsForRender(reopened, textures);
    const auto model = modelsForRender.get(id);
    REQUIRE(model->bounds);
    CHECK(model->bounds->maximum.y == 4);

    eld::render::RenderScene scene;
    scene.camera.viewportWidth = 64;
    scene.camera.viewportHeight = 64;
    scene.camera.position = {1, 1, -8};
    scene.objects.push_back({.model = model});
    const auto frame = eld::render::SoftwareRenderer{}.render(scene);
    const auto* pixels = frame.color().data();
    CHECK(std::ranges::any_of(std::span(pixels, 64 * 64), [](auto pixel) { return pixel.red != 0; }));

    const auto changed = compile(triangle(false, 7.0f));
    models.update(id, changed);
    CHECK(*eld::assets::model::ModelStore(eld::cache::Cache(fixture.root)).read(id) == changed);
    CHECK(models.count() == 1);
    const auto snapshot = [&] {
        std::vector<Bytes> files;
        for (const auto* name : {"main_file_cache.dat", "main_file_cache.idx0", "main_file_cache.idx1",
                                 "main_file_cache.idx2", "main_file_cache.idx3", "main_file_cache.idx4"}) {
            std::ifstream input(fixture.root / name, std::ios::binary);
            REQUIRE(input);
            files.emplace_back(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
        }
        return files;
    };
    const auto original = snapshot();
    auto invalid = triangle(false, 0.5f);
    CHECK_THROWS_AS(models.update(id, ModelCompiler{}.compile(GlbReader{}.read(invalid.bytes()))), ModelCompileError);
    CHECK(snapshot() == original);
}

TEST_CASE("OBJ imports and exports polygon loops, relative indices, seams and normals", "[model-interchange]") {
    const std::string_view obj =
        "o Test polygon\n"
        "v 0 0 0\nv 4 0 0\nv 4 4 0\nv 0 4 0\n"
        "vt 0 0\nvt 1 0\nvt 1 1\nvt 0 1\n"
        "vn 0 0 1\ns off\nf -4/1/1 -3/2/1 -2/3/1 -1/4/1\n"
        "f 1/2/1 3/3/1 4/4/1\n";
    const auto bytes = std::span(reinterpret_cast<const std::uint8_t*>(obj.data()), obj.size());
    const auto document = ObjReader{}.read(bytes);
    const auto& mesh = document.meshes.at(0);
    REQUIRE(mesh.faces.size() == 2);
    CHECK(mesh.faces[0].corners.size() == 4);
    CHECK(mesh.vertices.size() == 4);
    CHECK(mesh.faces[0].corners[0].vertex == mesh.faces[1].corners[0].vertex);
    CHECK(mesh.faces[0].corners[0].uv->x != mesh.faces[1].corners[0].uv->x);
    const auto written = ObjWriter{}.write(document);
    CHECK(ObjWriter{}.write(ObjReader{}.read(written)) == written);
    CHECK_THROWS_AS(ModelCompiler{}.compile(document), ModelCompileError);
    CHECK(ModelCompiler{}.compile(document, {.dropNonNativeAttributes = true}).faces.size() == 3);

    CacheFixture fixture;
    const eld::assets::image::TextureStore store{eld::cache::Cache(fixture.root)};
    eld::graphics::TextureLibrary textures(store);
    auto fractional = document;
    fractional.meshes.front().vertices.front().position.x = 0.125f;
    CHECK_THROWS_AS(ModelCompiler{}.compile(fractional, {.dropNonNativeAttributes = true}), ModelCompileError);
    CHECK(ModelCompiler{}.compile(fractional, {.dropNonNativeAttributes = true,
        .quantizePositions = true}).vertices.front().x == 0);
    const auto preview = eld::graphics::ModelBuilder(textures).build(fractional);
    REQUIRE(preview->meshes.size() == 1);
    CHECK(preview->meshes.front().indices.size() == 9);
}

TEST_CASE("GLB owns embedded texture pixels and animation data after import", "[gltf][model]") {
    auto fixture = triangle(false);
    const int uv = fixture.floats({0, 0, 1, 0, 0, 1}, "VEC2", 3);
    const int times = fixture.floats({0, 2}, "SCALAR", 2);
    const int keys = fixture.floats({0, 0, 0, 1, 2, 3}, "VEC3", 2);
    const eld::graphics::RgbaImage image{1, 1, {{12, 34, 56, 255}}};
    const auto png = eld::graphics::PngWriter{}.encode(image);
    fixture.append(png, "SCALAR", 5121, png.size());
    fixture.primitives = {R"({"attributes":{"POSITION":0,"TEXCOORD_0":)" + std::to_string(uv) + R"(},"material":0})"};
    fixture.extras = R"(,"images":[{"mimeType":"image/png","bufferView":)" +
        std::to_string(fixture.views.size() - 1) + R"(}],"textures":[{"source":0}],)"
        R"("materials":[{"pbrMetallicRoughness":{"baseColorTexture":{"index":0}}}],)"
        R"("animations":[{"samplers":[{"input":)" + std::to_string(times) + R"(,"output":)" +
        std::to_string(keys) + R"(}],"channels":[{"sampler":0,"target":{"node":0,"path":"translation"}}]}])";
    const auto document = GlbReader{}.read(fixture.bytes());
    REQUIRE(document.textures.size() == 1);
    CHECK(std::get<eld::graphics::RgbaImage>(document.textures.front().source) == image);
    using eld::render::TextureFilter;
    using eld::render::MipmapFilter;

    struct SamplingCase {
        int value;
        TextureFilter minification;
        MipmapFilter mipmap;
    };

    const std::array cases{
        SamplingCase{9728, TextureFilter::Nearest, MipmapFilter::None},
        SamplingCase{9729, TextureFilter::Linear, MipmapFilter::None},
        SamplingCase{9984, TextureFilter::Nearest, MipmapFilter::Nearest},
        SamplingCase{9985, TextureFilter::Linear, MipmapFilter::Nearest},
        SamplingCase{9986, TextureFilter::Nearest, MipmapFilter::Linear},
        SamplingCase{9987, TextureFilter::Linear, MipmapFilter::Linear}
    };

    for (const auto& entry : cases) {
        auto sampled = fixture;
        const std::string original = R"("textures":[{"source":0}])";
        const auto position = sampled.extras.find(original);
        REQUIRE(position != std::string::npos);

        sampled.extras.replace(position, original.size(),
            R"("textures":[{"source":0,"sampler":0}],"samplers":[{"magFilter":9728,"minFilter":)" +
            std::to_string(entry.value) + "}]");

        const auto imported = GlbReader{}.read(sampled.bytes());
        REQUIRE(imported.textures.size() == 1);
        const auto& sampling = imported.textures.front().sampling;

        CHECK_FALSE(sampling.linear);
        CHECK(sampling.minification.value_or(TextureFilter::Nearest)
            == entry.minification);
        CHECK(sampling.mipmap == entry.mipmap);
    }

    REQUIRE(document.animations.size() == 1);
    const auto& track = document.animations.front().tracks.at(0);
    CHECK(track.node == document.nodes.at(0).id);
    CHECK(track.keys.at(1).time == 2);
    CHECK(track.keys.at(1).value.z == 3);
    CHECK_THROWS_AS(ModelCompiler{}.compile(document), ModelCompileError);
}
