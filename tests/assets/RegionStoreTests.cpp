#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <span>
#include <stdexcept>
#include <utility>

#include <zlib.h>

#include "archive/Archive.h"
#include "archive/ArchiveHashes.h"
#include "archive/ArchiveWriter.h"
#include "binary/ByteReader.h"
#include "binary/ByteWriter.h"
#include "binary/Compression.h"
#include "cache/Sector.h"
#include "map/MapIndexData.h"
#include "region/RegionStore.h"

namespace {
namespace fs = std::filesystem;
using Bytes = std::vector<std::uint8_t>;
using eld::archive::Archive;
using eld::archive::ArchiveCompression;
using eld::archive::ArchiveWriter;
using eld::archive::hashName;
using eld::binary::ByteReader;
using eld::binary::ByteWriter;
using eld::binary::CompressionType;
using eld::cache::CompressionState;
using eld::cache::IndexEntry;
using eld::cache::IndexId;
using eld::cache::Sector;
using eld::region::RegionData;
using eld::region::RegionStore;

constexpr auto CacheFiles = std::array{
    "main_file_cache.dat", "main_file_cache.idx0", "main_file_cache.idx1",
    "main_file_cache.idx2", "main_file_cache.idx3", "main_file_cache.idx4"
};
constexpr std::uint16_t EditedId = 0x3412;
constexpr std::uint16_t UntouchedId = 0xfe01;
constexpr std::uint16_t NewId = 0x4567;
constexpr std::uint16_t MapArchiveId = 5;

Bytes readBytes(const fs::path& path) {
    std::ifstream input(path, std::ios::binary);
    REQUIRE(input);
    return {std::istreambuf_iterator<char>(input), {}};
}

bool hasPrefix(std::span<const std::uint8_t> bytes, std::span<const std::uint8_t> prefix) {
    return bytes.size() >= prefix.size() && std::ranges::equal(bytes.first(prefix.size()), prefix);
}

struct CacheFixture {
    explicit CacheFixture(bool emptyMapIndex = false) {
        auto pattern = (fs::temp_directory_path() / "eldoria-region-store-XXXXXX").string();
        const auto* created = ::mkdtemp(pattern.data());
        REQUIRE(created);
        root = created;
        for (const auto* name : CacheFiles) {
            REQUIRE(std::ofstream(root / name, std::ios::binary));
        }

        const eld::cache::Cache cache(root);
        auto maps = cache.open(IndexId::Maps);
        ByteWriter versions;
        ByteWriter checksums;
        const auto addMap = [&](const Bytes& payload, std::uint16_t version) {
            auto stored = eld::binary::compress(payload, CompressionType::Gzip);
            versions.writeU16(version);
            checksums.writeU32(static_cast<std::uint32_t>(crc32_z(0, stored.data(), stored.size())));
            stored.push_back(static_cast<std::uint8_t>(version >> 8));
            stored.push_back(static_cast<std::uint8_t>(version));
            return maps.create({std::move(stored), CompressionType::None});
        };

        ByteWriter index;
        if (!emptyMapIndex) {
            // The first tile has redundant underlay tags and a noncanonical height step.
            originalTerrain = {82, 86, 1, 1};
            originalTerrain.resize(RegionData::TileCount + 3, 0);
            REQUIRE(addMap(originalTerrain, 65535) == 0);
            REQUIRE(addMap({0}, 7) == 1);
            REQUIRE(addMap(Bytes(RegionData::TileCount, 0), 23) == 2);
            REQUIRE(addMap({0}, 42) == 3);

            // Use unsorted records and noncanonical preload bytes to test exact preservation.
            index.writeBytes(Bytes{0xfe, 1, 0, 2, 0, 3, 7, 0x34, 0x12, 0, 0, 0, 1, 2});
        }

        const auto archive = ArchiveWriter({
            {hashName("map_crc"), checksums.takeData()},
            {hashName("anim_index"), {41, 23, 92}},
            {hashName("map_index"), index.takeData()},
            {hashName("map_version"), versions.takeData()},
            {hashName("anim_index"), {81, 1, 7, 0}},
        }).serialize(ArchiveCompression::MemberBzip2);
        auto config = cache.open(IndexId::Config);
        for (std::uint16_t id = 0; id < MapArchiveId; ++id) {
            REQUIRE(config.create({{0}, CompressionType::None}) == id);
        }
        REQUIRE(config.create({archive, CompressionType::None}) == MapArchiveId);
    }

    ~CacheFixture() {
        std::error_code ignored;
        fs::remove_all(root, ignored);
    }

    std::array<Bytes, CacheFiles.size()> snapshot() const {
        std::array<Bytes, CacheFiles.size()> bytes;
        for (std::size_t i = 0; i < CacheFiles.size(); ++i) {
            bytes[i] = readBytes(root / CacheFiles[i]);
        }
        return bytes;
    }

    fs::path root;
    Bytes originalTerrain;
};

RegionData authoredRegion(std::uint16_t id = NewId) {
    RegionData region{.id = id};
    const RegionData::Position sample{9, 3};
    region.tile(0, sample) = {-2040, 174, 255, 11, 3, 32};
    region.tile(1, sample) = {-2280, 1, 0, 2, 1, 31};
    region.tile(2, sample) = {-2280, 0, 4, 0, 2, 8};
    region.tile(3, sample) = {-4320, 7, 13, 5, 0, 0};
    region.locations = {
        {1, 0, {3, 63}, 11, 3},
        {1, 0, {3, 63}, 11, 3},
        {1, 0, {3, 63}, 2, 0},
        {1, 1, {1, 9}, 6, 2},
        {3, 2, {0, 1}, 10, 0},
        {3, 3, {63, 63}, 63, 1},
    };
    return region;
}

Archive mapArchive(const eld::cache::Cache& cache) {
    return eld::archive::load(cache.open(IndexId::Config), MapArchiveId);
}

void checkUnchangedMembers(const Archive& before, const Archive& after) {
    REQUIRE(after.count() == before.count());
    for (const auto& original : before.list()) {
        const auto& saved = after.get(original.id);
        CHECK(saved.nameHash == original.nameHash);
        if (original.nameHash == hashName("anim_index")) {
            CHECK(saved.payload == original.payload);
            REQUIRE(saved.compressedSize == original.compressedSize);
            const auto oldBytes = std::span(before.getPayload()).subspan(original.data.offset, original.data.size);
            const auto newBytes = std::span(after.getPayload()).subspan(saved.data.offset, saved.data.size);
            CHECK(std::ranges::equal(oldBytes, newBytes));
        }
    }
}

void checkFileMetadata(const eld::cache::Store& maps, const Archive& archive,
                       std::uint16_t id, std::uint16_t version) {
    CAPTURE(id);
    const auto file = maps.get(id);
    CHECK(file.getCompressionType() == CompressionType::Gzip);
    const auto stored = file.getBytes(CompressionState::Compressed);
    REQUIRE(stored.size() > 2);
    const auto gzip = std::span(stored).first(stored.size() - 2);
    CHECK(ByteReader(std::span(stored).last(2)).readU16() == version);
    const auto& versions = archive.get("map_version").payload;
    const auto& checksums = archive.get("map_crc").payload;
    REQUIRE(versions.size() >= (std::size_t{id} + 1) * 2);
    REQUIRE(checksums.size() >= (std::size_t{id} + 1) * 4);
    CHECK(ByteReader(std::span(versions).subspan(std::size_t{id} * 2, 2)).readU16() == version);
    CHECK(ByteReader(std::span(checksums).subspan(std::size_t{id} * 4, 4)).readU32() ==
          crc32_z(0, gzip.data(), gzip.size()));
}
}

TEST_CASE("RegionStore creates a region with exact native terrain and placement readback", "[region-store]") {
    const CacheFixture fixture;
    const eld::cache::Cache cache(fixture.root);
    const auto archive = mapArchive(cache);
    RegionStore store(cache);
    const auto originalRegion = store.read(UntouchedId);
    const auto originalCache = fixture.snapshot();
    const auto region = authoredRegion();

    store.create(region);

    REQUIRE(store.contains(region.id));
    CHECK(store.listIds() == std::vector<std::uint16_t>{EditedId, NewId, UntouchedId});
    CHECK(store.count() == 3);
    CHECK(store.read(region.id) == region);
    const RegionStore fresh{eld::cache::Cache(fixture.root)};
    CHECK(fresh.read(region.id) == region);
    CHECK(fresh.read(UntouchedId) == originalRegion);
    CHECK(fresh.read(NewId).locations[0] == fresh.read(NewId).locations[1]);

    const auto index = eld::map::readMapIndex(cache);
    REQUIRE(index.find(NewId));
    CHECK(*index.find(NewId) == eld::map::MapIndexEntry{NewId, 4, 5, false});
    const auto saved = mapArchive(cache);
    auto expectedIndex = archive.get("map_index").payload;
    expectedIndex.insert(expectedIndex.end(), {0x45, 0x67, 0, 4, 0, 5, 0});
    CHECK(saved.get("map_index").payload == expectedIndex);
    checkUnchangedMembers(archive, saved);
    const auto maps = cache.open(IndexId::Maps);
    checkFileMetadata(maps, saved, 4, 1);
    checkFileMetadata(maps, saved, 5, 1);
    for (const auto* name : {"map_version", "map_crc"}) {
        CHECK(hasPrefix(saved.get(name).payload, archive.get(name).payload));
    }
    const auto updatedCache = fixture.snapshot();
    CHECK(hasPrefix(updatedCache[0], originalCache[0]));
    CHECK(hasPrefix(updatedCache[5], originalCache[5]));
    CHECK(std::equal(originalCache.begin() + 2, originalCache.begin() + 5, updatedCache.begin() + 2));
}

TEST_CASE("RegionStore keeps native file IDs and untouched bytes during updates", "[region-store]") {
    const CacheFixture fixture;
    const eld::cache::Cache cache(fixture.root);
    RegionStore store(cache);
    const auto& cached = store.read(EditedId);
    auto region = cached;
    region.tile(3, {63, 63}).underlay = 174;
    region.locations = authoredRegion().locations;
    const auto archive = mapArchive(cache);
    const auto previous = fixture.snapshot();
    const auto maps = cache.open(IndexId::Maps);
    const auto oldTerrain = maps.get(2).getBytes(CompressionState::Compressed);
    const auto oldLocations = maps.get(3).getBytes(CompressionState::Compressed);

    store.update(region);

    CHECK(cached == region);
    CHECK(&store.read(EditedId) == &cached);
    CHECK(RegionStore(cache).read(EditedId) == region);
    const auto index = eld::map::readMapIndex(cache);
    REQUIRE(index.find(EditedId));
    CHECK(*index.find(EditedId) == eld::map::MapIndexEntry{EditedId, 0, 1, true});
    auto expectedTerrain = fixture.originalTerrain;
    REQUIRE_FALSE(expectedTerrain.empty());
    REQUIRE(expectedTerrain.back() == 0);
    expectedTerrain.back() = 255;
    expectedTerrain.push_back(0);
    CHECK(maps.get(0).getBytes() == expectedTerrain);
    CHECK(maps.get(2).getBytes(CompressionState::Compressed) == oldTerrain);
    CHECK(maps.get(3).getBytes(CompressionState::Compressed) == oldLocations);
    const auto saved = mapArchive(cache);
    CHECK(saved.get("map_index").payload == archive.get("map_index").payload);
    checkUnchangedMembers(archive, saved);
    checkFileMetadata(maps, saved, 0, 1);
    checkFileMetadata(maps, saved, 1, 8);
    for (const auto& [name, offset] : {std::pair{"map_version", 4}, std::pair{"map_crc", 8}}) {
        CHECK(std::ranges::equal(std::span(saved.get(name).payload).subspan(offset),
                                 std::span(archive.get(name).payload).subspan(offset)));
    }
    const auto current = fixture.snapshot();
    CHECK(hasPrefix(current[0], previous[0]));
    CHECK(current[5].size() == previous[5].size());
    CHECK(std::ranges::equal(std::span(current[5]).subspan(2 * IndexEntry::TotalSize),
                             std::span(previous[5]).subspan(2 * IndexEntry::TotalSize)));
}

TEST_CASE("RegionStore can create the first native region", "[region-store]") {
    const CacheFixture fixture(true);
    const eld::cache::Cache cache(fixture.root);
    RegionStore store(cache);
    REQUIRE(store.count() == 0);
    const auto region = authoredRegion();
    store.create(region);
    CHECK(RegionStore(cache).read(region.id) == region);
    const auto index = eld::map::readMapIndex(cache);
    REQUIRE(index.find(region.id));
    CHECK(*index.find(region.id) == eld::map::MapIndexEntry{region.id, 0, 1, false});
}

TEST_CASE("RegionStore uses file ID 65535 as the second of two available append slots", "[region-store]") {
    const CacheFixture fixture;
    fs::resize_file(fixture.root / CacheFiles[5], std::size_t{65534} * IndexEntry::TotalSize);
    const eld::cache::Cache cache(fixture.root);
    RegionStore store(cache);
    auto region = authoredRegion();
    store.create(region);

    const auto index = eld::map::readMapIndex(cache);
    REQUIRE(index.find(region.id));
    CHECK(*index.find(region.id) == eld::map::MapIndexEntry{region.id, 65534, 65535, false});
    const auto maps = cache.open(IndexId::Maps);
    const auto archive = mapArchive(cache);
    checkFileMetadata(maps, archive, 65534, 1);
    checkFileMetadata(maps, archive, 65535, 1);
    CHECK(archive.get("map_version").payload.size() == 65536u * 2);
    CHECK(archive.get("map_crc").payload.size() == 65536u * 4);

    region.locations.pop_back();
    store.update(region);
    CHECK(RegionStore(cache).read(region.id) == region);
    checkFileMetadata(maps, mapArchive(cache), 65535, 2);
}

TEST_CASE("RegionStore rejects invalid writes before changing any cache bytes", "[region-store]") {
    const CacheFixture fixture;
    const eld::cache::Cache cache(fixture.root);
    RegionStore store(cache);
    auto newRegion = authoredRegion();
    auto existing = store.read(EditedId);

    SECTION("Create rejects an existing region ID") {
        const auto before = fixture.snapshot();
        CHECK_THROWS_AS(store.create(existing), std::invalid_argument);
        CHECK(fixture.snapshot() == before);
    }
    SECTION("Update rejects a missing region ID") {
        const auto before = fixture.snapshot();
        CHECK_THROWS_AS(store.update(newRegion), std::out_of_range);
        CHECK(fixture.snapshot() == before);
    }
    SECTION("Create rejects an index with only one append slot even when it has gaps") {
        fs::resize_file(fixture.root / CacheFiles[5], std::size_t{65535} * IndexEntry::TotalSize);
        const auto before = fixture.snapshot();
        CHECK_THROWS_AS(store.create(newRegion), std::runtime_error);
        CHECK(fixture.snapshot() == before);
    }
    SECTION("Create checks whether the second append slot is reserved in metadata") {
        const auto archive = mapArchive(cache);
        const auto& crc = archive.get("map_crc");
        ByteWriter checksums(crc.payload);
        checksums.resize(6 * 4);
        checksums.setU32(5 * 4, 1);
        ArchiveWriter writer(archive);
        writer.replace(crc.id, checksums.takeData());
        cache.open(IndexId::Config).update(MapArchiveId, {writer.serialize(), CompressionType::None});

        const auto before = fixture.snapshot();
        CHECK_THROWS_AS(store.create(newRegion), std::runtime_error);
        CHECK(fixture.snapshot() == before);
    }
    SECTION("Update rejects file IDs shared with another region") {
        const auto archive = mapArchive(cache);
        const auto& mapIndex = archive.get("map_index");
        ByteWriter index(mapIndex.payload);
        index.setU16(4, 1);
        ArchiveWriter writer(archive);
        writer.replace(mapIndex.id, index.takeData());
        cache.open(IndexId::Config).update(MapArchiveId, {writer.serialize(), CompressionType::None});

        const auto before = fixture.snapshot();
        CHECK_THROWS_AS(store.update(existing), std::runtime_error);
        CHECK(fixture.snapshot() == before);
    }
    SECTION("Both operations reject unencodable terrain") {
        newRegion.tile(3, {63, 63}).height = 1;
        existing.tile(3, {63, 63}).underlay = 175;
        const auto before = fixture.snapshot();
        CHECK_THROWS_AS(store.create(newRegion), std::invalid_argument);
        CHECK(fixture.snapshot() == before);
        CHECK_THROWS_AS(store.update(existing), std::invalid_argument);
        CHECK(fixture.snapshot() == before);
    }
    SECTION("Both operations reject malformed placement order or fields") {
        std::swap(newRegion.locations.front(), newRegion.locations.back());
        existing.locations = {{1, 4, {0, 0}, 10, 0}};
        const auto before = fixture.snapshot();
        CHECK_THROWS_AS(store.create(newRegion), std::invalid_argument);
        CHECK(fixture.snapshot() == before);
        CHECK_THROWS_AS(store.update(existing), std::invalid_argument);
        CHECK(fixture.snapshot() == before);
    }
    CHECK_FALSE(store.contains(NewId));
}

TEST_CASE("RegionStore extends a valid short DAT tail owned by another index", "[region-store]") {
    const CacheFixture fixture;
    const eld::cache::Cache cache(fixture.root);
    auto models = cache.open(IndexId::Models);
    const Bytes payload{12, 31, 47};
    const auto modelId = models.create({payload, CompressionType::None});
    const auto tail = models.get(modelId).getEntry().firstSector;
    const auto dataPath = fixture.root / CacheFiles[0];
    fs::resize_file(dataPath, tail * Sector::TotalSize + Sector::HeaderSize + payload.size());
    const auto before = readBytes(dataPath);
    const auto ownerIndex = readBytes(fixture.root / CacheFiles[2]);

    RegionStore store(cache);
    const auto region = authoredRegion();
    store.create(region);

    CHECK(RegionStore(cache).read(region.id) == region);
    CHECK(cache.open(IndexId::Maps).get(4).getEntry().firstSector == tail + 1);
    CHECK(models.get(modelId).getBytes() == payload);
    CHECK(readBytes(fixture.root / CacheFiles[2]) == ownerIndex);
    CHECK(hasPrefix(readBytes(dataPath), before));
}
