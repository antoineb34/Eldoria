#include <algorithm>
#include <array>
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

#include "archive/ArchiveHashes.h"
#include "archive/ArchiveReader.h"
#include "archive/ArchiveWriter.h"
#include "binary/ByteReader.h"
#include "binary/ByteWriter.h"
#include "binary/Compression.h"
#include "cache/Sector.h"

#include <zlib.h>
#include "cache/Cache.h"
#include "model/ModelDecoder.h"
#include "model/ModelEncoder.h"
#include "model/ModelStore.h"

namespace {

using Bytes = std::vector<std::uint8_t>;
using eld::binary::ByteReader;
using eld::assets::model::Face;
using eld::assets::model::Model;
using eld::assets::model::ModelDecoder;
using eld::assets::model::ModelEncoder;
using eld::assets::model::ModelStore;
using eld::assets::model::TextureMapping;
using eld::assets::model::Vertex;

constexpr std::size_t FooterSize = 18;
constexpr std::size_t MaxU16 = 65535;

Model triangle() {
    Model data;
    data.vertices = {{0, 0, 0}, {32, -32, 0}, {0, 0, 32}};
    data.faces = {{0, 1, 2, 4105}, {0, 2, 1, 65535}};
    return data;
}

void checkModel(const Model& expected, const Model& actual) {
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
    CHECK(std::ranges::equal(expected.vertices, actual.vertices, {}, vertexFields, vertexFields));
    CHECK(std::ranges::equal(expected.faces, actual.faces, {}, faceFields, faceFields));
    CHECK(std::ranges::equal(expected.textureMappings, actual.textureMappings, {}, mappingFields, mappingFields));
}

Bytes roundTrip(const Model& data) {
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
        REQUIRE(std::ofstream(root / ".asset-pipeline-copy"));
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
    // empty face table. Both layouts decode to the same Model.
    const Bytes native{
        1, 0xc0, 0,
        0, 1, 0, 0, 0, 0, 42, 0, 1, 0, 0, 2, 0, 0, 0, 0, 0, 0
    };
    const auto decoded = ModelDecoder{}.decode(native);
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
    Model data;
    data.vertices.resize(16);
    data.faces = {{10, 11, 12}, {10, 12, 13}, {13, 12, 14}, {12, 13, 15}};

    const auto payload = roundTrip(data);
    const auto types = std::span<const std::uint8_t>(payload).subspan(data.vertices.size(), data.faces.size());
    CHECK(std::ranges::equal(types, Bytes{1, 2, 3, 4}));
}

TEST_CASE("ModelEncoder uses full face indices when a reuse delta cannot fit", "[model]") {
    Model data;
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
    Model data;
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
    Model data;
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
    Model data;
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
        CHECK(files.get(id).decodedBytes() == payload);
        checkModel(source, *models.read(id));
    }
    CHECK(files.get(compressedId).compression() == CompressionType::Gzip);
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
        const auto original = files.get(entry.fileId).decodedBytes();
        eld::binary::BinaryLayout layout;
        const auto source = decoder.decode(original, &layout);

        REQUIRE(layout.covers(original.size()));
        REQUIRE_FALSE(layout.sections().empty());
        CHECK(layout.sections().back().name == "Footer");
        CHECK(layout.sections().back().size == FooterSize);
        CHECK(source == decoder.decode(original));
        const auto payload = encoder.encode(source);
        checkModel(source, decoder.decode(payload));
        REQUIRE(encoder.encode(source) == payload);
    }
    std::cout << "Round-tripped " << entries.size() << " native model entries in " << cachePath << '\n';
}

namespace {

const std::array SnapshotFiles{
    "main_file_cache.dat", "main_file_cache.idx0", "main_file_cache.idx1",
    "main_file_cache.idx2", "main_file_cache.idx3", "main_file_cache.idx4", "LATEST"
};

Bytes fileBytes(const std::filesystem::path& file) {
    std::ifstream input(file, std::ios::binary);
    REQUIRE(input);
    return {std::istreambuf_iterator<char>(input), {}};
}

auto snapshot(const EmptyCache& fixture) {
    std::array<Bytes, SnapshotFiles.size()> result;
    for (std::size_t i = 0; i < result.size(); ++i) {
        result[i] = fileBytes(fixture.root / SnapshotFiles[i]);
    }
    return result;
}

constexpr std::uint16_t MetadataArchive = 5;
using eld::binary::CompressionType;
constexpr auto None = eld::binary::CompressionType::None;
using eld::cache::IndexId;
using eld::archive::ArchiveReader;
using eld::archive::ArchiveWriter;

void modelMetadata(const eld::cache::Cache& cache, Bytes versions = {}, Bytes checksums = {}, Bytes flags = {},
                   CompressionType wrapper = None) {
    auto configs = cache.open(IndexId::Config);
    for (std::uint16_t i = 0; i < MetadataArchive; ++i) {
        REQUIRE(configs.create({{0}, None}) == i);
    }
    const ArchiveWriter archive({
        {eld::archive::hashName("model_version"), std::move(versions)},
        {eld::archive::hashName("model_crc"), std::move(checksums)},
        {eld::archive::hashName("model_index"), std::move(flags)},
        {eld::archive::hashName("unrelated.dat"), Bytes(800, 65)}
    });
    REQUIRE(configs.create({archive.serialize(eld::archive::ArchiveCompression::MemberBzip2), wrapper}) ==
            MetadataArchive);
    std::ofstream(cache.list().front().path.parent_path() / "LATEST") << "revision-000003\n";
}

std::vector<std::uint8_t> storedMember(const eld::archive::Archive& archive, const char* member) {
    const auto& file = archive.get(member);
    const auto bytes = std::span(archive.payload()).subspan(file.data.offset, file.data.size);
    return {bytes.begin(), bytes.end()};
}

void verifyModelMetadata(const eld::cache::Cache& cache, eld::assets::model::ModelId id,
                         std::uint16_t version, std::uint8_t flags) {
    const auto archive = ArchiveReader{}.read(cache.open(IndexId::Config), MetadataArchive);
    const auto& versionBytes = archive.get("model_version").payload;
    const auto& crcBytes = archive.get("model_crc").payload;
    const auto& flagBytes = archive.get("model_index").payload;
    const auto bytes = cache.open(IndexId::Models).get(id).storedBytes();
    REQUIRE(bytes.size() > 2);
    REQUIRE(flagBytes.size() > id);
    REQUIRE(versionBytes.size() == flagBytes.size() * 2);
    REQUIRE(crcBytes.size() == flagBytes.size() * 4);
    CHECK(flagBytes[id] == flags);
    CHECK(ByteReader(std::span(versionBytes).subspan(std::size_t{id} * 2)).readU16() == version);
    CHECK(ByteReader(std::span(bytes).last(2)).readU16() == version);
    CHECK(ByteReader(std::span(crcBytes).subspan(std::size_t{id} * 4)).readU32() ==
          crc32_z(0, bytes.data(), bytes.size() - 2));
}

}

TEST_CASE("ModelStore publishes payload and metadata together on a staged cache", "[model][cache]") {
    const EmptyCache fixture;
    const eld::cache::Cache cache(fixture.root);
    const auto wrapper = GENERATE(None, CompressionType::Gzip, CompressionType::Bzip2);
    modelMetadata(cache, {}, {}, {}, wrapper);
    const auto before = ArchiveReader{}.read(cache.open(IndexId::Config), MetadataArchive);
    ModelStore models(cache);

    const auto original = triangle();
    const auto otherId = models.create(original);
    CHECK(otherId == 0);
    auto mesh = original;
    mesh.faces.front().color = 116;
    const auto id = models.create(mesh);
    CHECK(id == 1);
    const auto unchanged = cache.open(IndexId::Models).get(otherId).storedBytes();
    CHECK(*ModelStore(eld::cache::Cache(fixture.root)).read(id) == mesh);
    verifyModelMetadata(cache, id, 1, 0);
    ModelStore stale(cache);
    const auto held = stale.read(id);
    CHECK(models.find(id) == models.read(id));

    mesh.faces.front().alpha = 70;
    models.update(id, mesh);
    CHECK(*ModelStore(eld::cache::Cache(fixture.root)).read(id) == mesh);
    CHECK(cache.open(IndexId::Models).get(otherId).storedBytes() == unchanged);
    verifyModelMetadata(cache, otherId, 1, 0);
    verifyModelMetadata(cache, id, 2, 0);
    const auto after = ArchiveReader{}.read(cache.open(IndexId::Config), MetadataArchive);
    CHECK(ArchiveReader{}.wrapperCompression(cache.open(IndexId::Config).get(MetadataArchive)) == wrapper);
    CHECK(before.get("unrelated.dat").payload == after.get("unrelated.dat").payload);
    CHECK(storedMember(before, "unrelated.dat") == storedMember(after, "unrelated.dat"));

    const auto published = snapshot(fixture);
    CHECK(stale.read(id) == held);
    CHECK(held->faces.front().alpha == 0);
    CHECK_THROWS_AS(stale.update(id, original), eld::cache::WriteConflict);
    CHECK(snapshot(fixture) == published);
    stale.refresh(id);
    CHECK(*stale.read(id) == mesh);

    mesh.vertices[0].x = 0.25f;
    CHECK_THROWS_AS(models.update(id, mesh), std::invalid_argument);
    CHECK_THROWS_AS(models.update(2, original), std::out_of_range);
    CHECK(snapshot(fixture) == published);

    const auto same = *stale.read(id);
    models.update(id, same);
    const auto republished = snapshot(fixture);
    CHECK_THROWS_AS(stale.update(id, same), eld::cache::WriteConflict);
    CHECK(snapshot(fixture) == republished);
    verifyModelMetadata(cache, id, 3, 0);
}

TEST_CASE("ModelStore wraps the native version and retains nonzero model flags", "[model][cache]") {
    const EmptyCache fixture;
    const eld::cache::Cache cache(fixture.root);
    const auto source = triangle();
    auto bytes = eld::binary::compress(ModelEncoder{}.encode(source), CompressionType::Gzip);
    eld::binary::ByteWriter checksum;
    checksum.writeU32(static_cast<std::uint32_t>(crc32_z(0, bytes.data(), bytes.size())));
    bytes.push_back(0xff);
    bytes.push_back(0xff);
    const auto id = cache.open(IndexId::Models).create({std::move(bytes), None});
    modelMetadata(cache, {0xff, 0xff}, checksum.takeData(), {0xa5}, CompressionType::Gzip);
    verifyModelMetadata(cache, id, 65535, 0xa5);

    auto edited = source;
    edited.faces.front().color = 372;
    ModelStore(cache).update(id, edited);
    verifyModelMetadata(cache, id, 1, 0xa5);
    CHECK(*ModelStore(cache).read(id) == edited);
}

TEST_CASE("Isolated cache edits require a marked copy and roll back failed published verification", "[model][cache]") {
    const EmptyCache fixture;
    const eld::cache::Cache cache(fixture.root);
    modelMetadata(cache);
    auto before = snapshot(fixture);
    const auto marker = fixture.root / ".asset-pipeline-copy";
    REQUIRE(std::filesystem::remove(marker));
    CHECK_THROWS_AS(ModelStore(cache).create(triangle()), std::invalid_argument);
    CHECK(snapshot(fixture) == before);
    REQUIRE(std::ofstream(marker));
    const auto dat = fixture.root / "main_file_cache.dat";
    const auto mode = std::filesystem::perms::owner_read;
    std::filesystem::permissions(dat, mode);

    int checks = 0;
    CHECK_THROWS_AS(cache.editStaged([](const auto& candidate) {
        candidate.open(IndexId::Models).create({{1, 2, 3}, None});
    }, [&](const auto& checked) {
        REQUIRE(checked.open(IndexId::Models).get(0).storedBytes() == Bytes{1, 2, 3});
        if (++checks == 2) {
            throw std::runtime_error("Simulated post-publication verification failure");
        }
    }), std::runtime_error);
    CHECK(checks == 2);
    CHECK(snapshot(fixture) == before);
    CHECK(std::filesystem::status(dat).permissions() == mode);
    CHECK(ModelStore(cache).create(triangle()) == 0);
    CHECK(std::filesystem::status(dat).permissions() == mode);
}

TEST_CASE("ModelStore append honors terminal model ID and rejects malformed metadata before mutation", "[model][cache]") {
    const EmptyCache fixture;
    const eld::cache::Cache cache(fixture.root);
    ModelStore models(cache);
    SECTION("last ID is usable with sparse existing slots") {
        modelMetadata(cache);
        std::filesystem::resize_file(fixture.root / "main_file_cache.idx1", MaxU16 * 6);
        CHECK(models.create(triangle()) == MaxU16);
        CHECK(*models.read(MaxU16) == triangle());
        verifyModelMetadata(cache, MaxU16, 1, 0);
        const auto published = snapshot(fixture);
        CHECK_THROWS_AS(models.create(triangle()), std::out_of_range);
        CHECK(snapshot(fixture) == published);
    }
    SECTION("malformed table size") {
        modelMetadata(cache, {1}, {}, {});
        const auto before = snapshot(fixture);
        CHECK_THROWS(models.create(triangle()));
        CHECK(snapshot(fixture) == before);
    }
    SECTION("nonzero metadata reserves the append ID") {
        modelMetadata(cache, {0, 1}, {0, 0, 0, 0}, {0});
        const auto before = snapshot(fixture);
        CHECK_THROWS(models.create(triangle()));
        CHECK(snapshot(fixture) == before);
    }
}

TEST_CASE("ModelStore preserves a legitimate short DAT tail and rejects a truncated tail", "[model][cache]") {
    const EmptyCache fixture;
    const eld::cache::Cache cache(fixture.root);
    modelMetadata(cache);
    const Bytes owner{0, 15, 3, 8};
    auto midi = cache.open(IndexId::Midi);
    const auto ownerId = midi.create({owner, None});
    const auto sector = midi.get(ownerId).entry().firstSector;
    const auto tail = (std::uintmax_t{sector} * eld::cache::Sector::TotalSize) + eld::cache::Sector::HeaderSize + owner.size();
    const auto dat = fixture.root / "main_file_cache.dat";
    ModelStore models(cache);
    SECTION("another index owns the final sector") {
        std::filesystem::resize_file(dat, tail);
        const auto before = snapshot(fixture);
        const auto id = models.create(triangle());
        const auto after = snapshot(fixture);
        CHECK(id == 0);
        CHECK(std::equal(before[0].begin(), before[0].end(), after[0].begin()));
        CHECK(after[4] == before[4]);
        CHECK(midi.get(ownerId).storedBytes() == owner);
        CHECK(cache.open(IndexId::Models).get(id).entry().firstSector == sector + 1);
    }
    SECTION("one byte of indexed payload is missing") {
        std::filesystem::resize_file(dat, tail - 1);
        const auto before = snapshot(fixture);
        CHECK_THROWS(models.create(triangle()));
        CHECK(snapshot(fixture) == before);
    }
}

TEST_CASE("ModelDecoder categorizes truncated sections and invalid triangle opcodes", "[model]") {
    const auto model = triangle();
    auto bytes = ModelEncoder{}.encode(model);
    bytes[model.vertices.size()] = 0;
    try {
        ModelDecoder{}.decode(bytes);
        FAIL("Invalid triangle opcode was accepted");
    } catch (const eld::assets::model::ModelDecodeError& error) {
        CHECK(error.kind() == eld::assets::model::ModelDecodeErrorKind::Opcode);
    }
    bytes = ModelEncoder{}.encode(model);
    bytes.erase(bytes.begin());
    try {
        ModelDecoder{}.decode(bytes);
        FAIL("Truncated model body was accepted");
    } catch (const eld::assets::model::ModelDecodeError& error) {
        CHECK(error.kind() == eld::assets::model::ModelDecodeErrorKind::Layout);
    }
}
