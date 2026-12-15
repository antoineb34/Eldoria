#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <span>
#include <stdexcept>
#include <string>
#include <system_error>
#include <tuple>
#include <vector>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators_range.hpp>

#include "binary/ByteReader.h"
#include "cache/Cache.h"
#include "model/ModelDecoder.h"
#include "model/ModelEncoder.h"
#include "model/ModelStore.h"

namespace {

using Bytes = std::vector<std::uint8_t>;
using eld::binary::ByteReader;
using eld::model::Face;
using eld::model::ModelData;
using eld::model::ModelDecoder;
using eld::model::ModelEncoder;
using eld::model::ModelStore;
using eld::model::TextureMapping;
using eld::model::Vertex;

constexpr std::size_t FooterSize = 18;
constexpr std::size_t MaxU16 = 65535;

ModelData triangle() {
    ModelData data;
    data.vertices = {{0, 0, 0}, {32, -32, 0}, {0, 0, 32}};
    data.faces = {{0, 1, 2, 4105}, {0, 2, 1, 65535}};
    return data;
}

void checkModel(const ModelData& expected, const ModelData& actual, std::uint16_t id = 0) {
    const auto vertexFields = [](const Vertex& vertex) {
        return std::tie(vertex.x, vertex.y, vertex.z, vertex.skin);
    };
    const auto faceFields = [](const Face& face) {
        return std::tie(face.a, face.b, face.c, face.color, face.priority, face.alpha,
                        face.renderType, face.skin, face.textureId, face.textureMappingIndex);
    };
    const auto mappingFields = [](const TextureMapping& mapping) {
        return std::tie(mapping.originVertex, mapping.uVertex, mapping.vVertex);
    };
    CHECK(actual.id == id);
    CHECK(std::ranges::equal(expected.vertices, actual.vertices, {}, vertexFields, vertexFields));
    CHECK(std::ranges::equal(expected.faces, actual.faces, {}, faceFields, faceFields));
    CHECK(std::ranges::equal(expected.textureMappings, actual.textureMappings, {}, mappingFields, mappingFields));
}

Bytes roundTrip(const ModelData& data) {
    const ModelEncoder encoder;
    const auto payload = encoder.encode(data);
    checkModel(data, ModelDecoder{}.decode(payload));
    CHECK(encoder.encode(data) == payload);
    return payload;
}

struct EmptyCache {
    EmptyCache() {
        auto name = (std::filesystem::temp_directory_path() / "eldoria-model-encoder-XXXXXX").string();
        const auto* created = ::mkdtemp(name.data());
        REQUIRE(created);
        root = created;
        REQUIRE(std::ofstream(root / "main_file_cache.dat", std::ios::binary));
        for (int i = 0; i < 5; ++i) {
            REQUIRE(std::ofstream(root / ("main_file_cache.idx" + std::to_string(i)), std::ios::binary));
        }
    }

    ~EmptyCache() {
        std::error_code error;
        std::filesystem::remove_all(root, error);
    }

    std::filesystem::path root;
};

}

TEST_CASE("ModelEncoder canonicalizes native defaults and leaves the ID to the cache", "[model]") {
    CHECK(roundTrip({}) == Bytes(FooterSize, 0));

    // One zero vertex with a two-byte zero X delta and a skin flag on an
    // empty face table. Both layouts decode to the same ModelData.
    const Bytes native{
        1, 0xc0, 0,
        0, 1, 0, 0, 0, 0, 42, 0, 1, 0, 0, 2, 0, 0, 0, 0, 0, 0
    };
    auto decoded = ModelDecoder{}.decode(native);
    decoded.id = 65535;
    REQUIRE(decoded.vertices.size() == 1);
    Bytes canonical(FooterSize + 1, 0);
    canonical[2] = 1;
    CHECK(roundTrip(decoded) == canonical);
}

TEST_CASE("ModelEncoder preserves independent optional sections in every combination", "[model]") {
    const auto options = GENERATE(Catch::Generators::range(0, 32));
    const bool renderTypes = (options & 1) != 0;
    const bool priorities = (options & 2) != 0;
    const bool alphas = (options & 4) != 0;
    const bool faceSkins = (options & 8) != 0;
    const bool vertexSkins = (options & 16) != 0;

    auto data = triangle();
    data.faces.front().renderType = renderTypes ? 1 : 0;
    data.faces.front().priority = priorities ? 255 : 254;
    data.faces.back().priority = 254;
    data.faces.back().alpha = alphas ? 255 : 0;
    if (faceSkins) {
        data.faces.front().skin = 0;
        data.faces.back().skin = 255;
    }
    if (vertexSkins) {
        data.vertices[0].skin = 255;
        data.vertices[1].skin = 0;
        data.vertices[2].skin = 42;
    }

    const auto payload = roundTrip(data);
    ByteReader footer(std::span<const std::uint8_t>(payload).last(FooterSize));
    footer.skip(5);
    CHECK(footer.readU8() == renderTypes);
    CHECK(footer.readU8() == (priorities ? 255 : 254));
    CHECK(footer.readU8() == alphas);
    CHECK(footer.readU8() == faceSkins);
    CHECK(footer.readU8() == vertexSkins);
}

TEST_CASE("ModelEncoder writes per-face bytes for a uniform priority of 255", "[model]") {
    auto data = triangle();
    for (auto& face : data.faces) {
        face.priority = 255;
    }
    const auto payload = roundTrip(data);
    const auto priorityOffset = data.vertices.size() + data.faces.size();
    CHECK(payload[payload.size() - FooterSize + 6] == 255);
    CHECK(payload[priorityOffset] == 255);
    CHECK(payload[priorityOffset + 1] == 255);
}

TEST_CASE("ModelEncoder preserves textured and typed faces with distinct mappings", "[model]") {
    auto data = triangle();
    data.textureMappings.resize(64, {2, 1, 0});
    data.textureMappings[0] = {1, 0, 2};
    data.faces.front().color = 0;
    data.faces.front().textureId = 0;
    data.faces.front().textureMappingIndex = 0;
    data.faces.back().renderType = 1;
    data.faces.back().textureId = 65535;
    data.faces.back().textureMappingIndex = 63;
    data.faces.push_back(Face{.a = 1, .b = 0, .c = 2, .color = 8450, .renderType = 1});
    data.faces.push_back(Face{.a = 2, .b = 1, .c = 0, .color = 65535});

    const auto payload = roundTrip(data);
    const auto info = std::span<const std::uint8_t>(payload).subspan(data.vertices.size() + data.faces.size(), 4);
    CHECK(std::ranges::equal(info, Bytes{2, 255, 1, 0}));
}

TEST_CASE("ModelEncoder uses all four face index compression opcodes", "[model]") {
    ModelData data;
    data.vertices.resize(16);
    data.faces = {{10, 11, 12}, {10, 12, 13}, {13, 12, 14}, {12, 13, 15}};

    const auto payload = roundTrip(data);
    const auto types = std::span<const std::uint8_t>(payload).subspan(data.vertices.size(), data.faces.size());
    CHECK(std::ranges::equal(types, Bytes{1, 2, 3, 4}));
}

TEST_CASE("ModelEncoder uses full face indices when a reuse delta cannot fit", "[model]") {
    ModelData data;
    data.vertices.resize(32001);

    SECTION("Opcode 3 with a positive delta beyond the limit") {
        data.faces = {{0, 16000, 0}, {0, 16000, 32000}};
    }
    SECTION("Opcode 4 with a positive delta beyond the limit") {
        data.faces = {{16000, 0, 0}, {0, 16000, 32000}};
    }
    SECTION("Opcode 3 with a negative delta beyond the limit") {
        data.faces = {{0, 16000, 32000}, {32000, 16000, 0}};
    }

    const auto payload = roundTrip(data);
    CHECK(payload[data.vertices.size() + 1] == 1);
}

TEST_CASE("ModelEncoder preserves signed smart delta boundaries", "[model]") {
    ModelData data;
    SECTION("coordinate deltas and unchanged vertices") {
        data.vertices = {{-64, 63, -65}, {-129, -1, -1}, {-16513, 16382, -16385},
                         {-130, -2, -2}, {-130, -2, -2}};
        const auto payload = roundTrip(data);
        CHECK(std::ranges::equal(std::span(payload).first(5), Bytes{7, 7, 7, 7, 0}));
        ByteReader lengths(std::span<const std::uint8_t>(payload).last(8));
        CHECK(lengths.readU16() == 7);
        CHECK(lengths.readU16() == 6);
        CHECK(lengths.readU16() == 8);
        CHECK(lengths.readU16() == 0);
    }
    SECTION("face index deltas") {
        data.vertices.resize(32767);
        data.faces = {{0, 16383, 32766}, {0, 32766, 16382}, {0, 16382, 16318},
                      {0, 16318, 16381}, {0, 16381, 16316}, {0, 16316, 16380}};
        const auto payload = roundTrip(data);
        ByteReader length(std::span<const std::uint8_t>(payload).last(2));
        CHECK(length.readU16() == 13);
    }
}

TEST_CASE("ModelEncoder reconstructs integer deltas when native coordinates round to floats", "[model]") {
    ModelData data;
    for (int i = 1; i <= 1024; ++i) {
        data.vertices.push_back({.x = static_cast<float>(i * 16383)});
    }
    data.vertices.push_back({.x = 16777216});
    data.vertices.push_back({.x = 16793600}); // Decoder rounds 16793599 to this value.
    data.vertices.push_back({.x = 16777215});

    const auto payload = roundTrip(data);
    ByteReader lengths(std::span<const std::uint8_t>(payload).last(8));
    CHECK(lengths.readU16() == 2054);
}

TEST_CASE("ModelEncoder accepts maximum native counts, indices and stream lengths", "[model]") {
    ModelData data;
    SECTION("maximum counts and the highest texture triangle vertex index") {
        data.vertices.resize(MaxU16);
        data.faces.resize(MaxU16);
        data.textureMappings.resize(255, {65534, 0, 1});
        data.faces.back().color = 65535;
        data.faces.back().textureId = 65535;
        data.faces.back().textureMappingIndex = 63;
        const auto payload = roundTrip(data);
        ByteReader footer(std::span<const std::uint8_t>(payload).last(FooterSize));
        CHECK(footer.readU16() == MaxU16);
        CHECK(footer.readU16() == MaxU16);
        CHECK(footer.readU8() == 255);
        ByteReader indexLength(std::span<const std::uint8_t>(payload).last(2));
        CHECK(indexLength.readU16() == MaxU16);
    }
    SECTION("highest face vertex index") {
        data.vertices.resize(MaxU16);
        data.faces = {{16383, 32766, 49149}, {16383, 49149, 65532}, {16383, 65532, 65534}};
        roundTrip(data);
    }
    SECTION("maximum coordinate stream length") {
        for (int i = 0; i < 32767; ++i) {
            data.vertices.push_back({.x = (i % 2 == 0 ? 65.0f : 0.0f)});
        }
        data.vertices.push_back({.x = 64});
        const auto payload = roundTrip(data);
        ByteReader lengths(std::span<const std::uint8_t>(payload).last(8));
        CHECK(lengths.readU16() == MaxU16);
    }
}

TEST_CASE("ModelEncoder rejects invalid or unrepresentable data before returning a payload", "[model]") {
    auto data = triangle();
    SECTION("vertex count") { data.vertices.resize(MaxU16 + 1); }
    SECTION("face count") { data.faces.resize(MaxU16 + 1); }
    SECTION("texture mapping count") { data.textureMappings.resize(256); }
    SECTION("fractional coordinate") { data.vertices[0].x = 0.5f; }
    SECTION("infinite coordinate") { data.vertices[0].y = std::numeric_limits<float>::infinity(); }
    SECTION("NaN coordinate") { data.vertices[0].z = std::numeric_limits<float>::quiet_NaN(); }
    SECTION("coordinate far beyond integer range") { data.vertices[0].x = 1e30f; }
    SECTION("positive coordinate delta overflow") { data.vertices[0].x = 16384; }
    SECTION("negative coordinate delta overflow") { data.vertices[0].x = -16385; }
    SECTION("face index outside vertex table") { data.faces[1].b = 3; }
    SECTION("face index wider than the native count") { data.faces[1].b = 65536; }
    SECTION("positive index delta overflow") {
        data.vertices.resize(16385);
        data.faces[0].a = 16384;
    }
    SECTION("negative index delta overflow") {
        data.vertices.resize(16386);
        data.faces = {{16383, 16384, 16385}, {16383, 16385, 0}};
    }
    SECTION("coordinate stream length overflow") {
        data.vertices.resize(32768);
        for (std::size_t i = 0; i < data.vertices.size(); ++i) {
            data.vertices[i].z = i % 2 == 0 ? 65.0f : 0.0f;
        }
    }
    SECTION("face index stream length overflow") {
        data.vertices.resize(65);
        data.faces.assign(MaxU16, {});
        data.faces.back().c = 64;
    }
    SECTION("mixed vertex skin presence") { data.vertices[0].skin = 0; }
    SECTION("mixed face skin presence") { data.faces[0].skin = 0; }
    SECTION("wide render type") { data.faces[0].renderType = 2; }
    SECTION("texture without a mapping") { data.faces[0].textureId = data.faces[0].color; }
    SECTION("mapping without a texture") { data.faces[0].textureMappingIndex = 0; }
    SECTION("different texture and colour words") {
        data.textureMappings = {{0, 1, 2}};
        data.faces[0].textureId = 65535;
        data.faces[0].textureMappingIndex = 0;
    }
    SECTION("face texture mapping outside the table") {
        data.textureMappings = {{0, 1, 2}};
        data.faces[0].textureId = data.faces[0].color;
        data.faces[0].textureMappingIndex = 1;
    }
    SECTION("face texture mapping wider than six bits") {
        data.textureMappings.resize(65);
        data.faces[0].textureId = data.faces[0].color;
        data.faces[0].textureMappingIndex = 64;
    }
    SECTION("invalid texture mapping vertex") { data.textureMappings = {{0, 1, 3}}; }
    SECTION("texture mapping vertex would truncate") { data.textureMappings = {{0, 1, 65536}}; }

    const ModelEncoder encoder;
    Bytes result{42};
    CHECK_THROWS_AS(result = encoder.encode(data), std::invalid_argument);
    CHECK(result == Bytes{42});
    CHECK(encoder.encode({}) == Bytes(FooterSize, 0));
}

TEST_CASE("ModelEncoder payloads read back through the cache and ModelStore", "[model]") {
    const EmptyCache fixture;
    const eld::cache::Cache cache(fixture.root);
    auto store = cache.open(eld::cache::IndexId::Models);
    const auto source = triangle();
    const auto payload = ModelEncoder{}.encode(source);

    using eld::binary::CompressionType;
    const auto uncompressedId = store.create({payload, CompressionType::None});
    const auto compressedId = store.create({payload, CompressionType::Gzip});
    const eld::cache::Cache reopened(fixture.root);
    const ModelStore models(reopened);
    const auto files = reopened.open(eld::cache::IndexId::Models);
    for (const auto id : {uncompressedId, compressedId}) {
        CAPTURE(id);
        CHECK(files.get(id).getBytes() == payload);
        checkModel(source, models.get(id), id);
    }
    CHECK(files.get(compressedId).getCompressionType() == CompressionType::Gzip);
}

TEST_CASE("ModelEncoder round trips every native model in the cache fixture", "[model][cache-fixture]") {
    const auto* cachePath = std::getenv("ELDORIA_ASSET_TEST_CACHE");
    if (!cachePath || !*cachePath) {
        SKIP("Set ELDORIA_ASSET_TEST_CACHE to the native review cache");
    }
    INFO(cachePath);
    const auto files = eld::cache::Cache(cachePath).open(eld::cache::IndexId::Models);
    const auto entries = files.list();
    REQUIRE_FALSE(entries.empty());
    const ModelDecoder decoder;
    const ModelEncoder encoder;
    for (const auto& entry : entries) {
        CAPTURE(entry.fileId);
        auto source = decoder.decode(files.get(entry.fileId).getBytes());
        source.id = entry.fileId;
        const auto payload = encoder.encode(source);
        checkModel(source, decoder.decode(payload));
        REQUIRE(encoder.encode(source) == payload);
    }
    std::cout << "Round-tripped " << entries.size() << " native model entries in " << cachePath << '\n';
}
