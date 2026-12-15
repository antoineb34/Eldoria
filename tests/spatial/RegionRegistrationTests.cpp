#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>
#include <zlib.h>

#include "archive/Archive.h"
#include "archive/ArchiveHashes.h"
#include "archive/ArchiveWriter.h"
#include "binary/ByteReader.h"
#include "binary/ByteWriter.h"
#include "cache/Cache.h"
#include "map/MapLoader.h"
#include "map/PlacementRevisions.h"

namespace {

namespace fs = std::filesystem;
using eld::binary::ByteReader;
using eld::binary::ByteWriter;
using eld::binary::CompressionType;
using eld::cache::Cache;
using eld::cache::CompressionState;
using eld::cache::IndexId;
using eld::map::MapLoader;
using eld::runtime::map::PlacementRevisions;
using eld::runtime::map::RegionRegistration;
using eld::world::TilePosition;
using Bytes = std::vector<std::uint8_t>;

constexpr TilePosition Spawn{130, 131, 0};
constexpr std::uint16_t Original = 0x0102;
constexpr std::uint16_t West = 0x0202;
constexpr std::uint16_t East = 0x0302;
constexpr std::uint16_t North = 0x0203;

std::string contents(const fs::path& path)
{
    std::ifstream file(path, std::ios::binary);
    REQUIRE(file.is_open());
    return {std::istreambuf_iterator<char>(file), {}};
}

struct CacheFixture {
    CacheFixture()
    {
        auto pattern = (fs::temp_directory_path() / "eldoria-region-registration-XXXXXX").string();
        const auto* created = ::mkdtemp(pattern.data());
        REQUIRE(created);
        root = created;
        base = root / "base";
        workspace = root / "workspace";
        REQUIRE(fs::create_directory(base));
        for (const auto* extension : {"dat", "idx0", "idx1", "idx2", "idx3", "idx4"}) {
            std::ofstream file(base / (std::string("main_file_cache.") + extension), std::ios::binary);
            REQUIRE(file);
        }
        auto config = Cache(base).open(IndexId::Config);
        for (int id = 0; id < 6; ++id) {
            config.create({{0}, CompressionType::None});
        }
        writeVersionList({}, {}, {});
    }

    ~CacheFixture()
    {
        std::error_code ignored;
        fs::remove_all(root, ignored);
    }

    void writeVersionList(Bytes index, Bytes versions, Bytes checksums) const
    {
        using eld::archive::hashName;
        const eld::archive::ArchiveWriter archive({
            {hashName("map_index"), std::move(index)},
            {hashName("map_version"), std::move(versions)},
            {hashName("map_crc"), std::move(checksums)},
            {hashName("unrelated"), {5, 3, 9}}
        });
        Cache(base).open(IndexId::Config).update(5, {archive.serialize(), CompressionType::None});
    }

    void resizeMapIndex(std::size_t entries) const
    {
        fs::resize_file(base / "main_file_cache.idx4", entries * eld::cache::IndexEntry::TotalSize);
    }

    void checkPublication(std::string_view latest, std::size_t revisions) const
    {
        if (latest.empty()) {
            CHECK_FALSE(fs::exists(workspace / "LATEST"));
        } else {
            CHECK(contents(workspace / "LATEST") == std::string(latest) + '\n');
        }
        std::size_t published = 0;
        for (const auto& entry : fs::directory_iterator(workspace)) {
            const auto name = entry.path().filename().string();
            CHECK_FALSE(name.starts_with(".save-"));
            CHECK_FALSE(name.starts_with(".latest-"));
            if (name.starts_with("revision-")) {
                ++published;
            }
        }
        CHECK(published == revisions);
    }

    fs::path root;
    fs::path base;
    fs::path workspace;
};

std::uint32_t storeOriginalMap(eld::cache::Store& maps, std::uint16_t id, const Bytes& bytes)
{
    auto gzip = eld::binary::compress(bytes, CompressionType::Gzip);
    const auto checksum = static_cast<std::uint32_t>(crc32_z(0, gzip.data(), gzip.size()));
    gzip.push_back(0x12);
    gzip.push_back(0x34);
    REQUIRE(maps.create({std::move(gzip), CompressionType::None}) == id);
    return checksum;
}

RegionRegistration authored(int x, int y)
{
    RegionRegistration region{.regionX = x, .regionY = y,
                              .locations = {{0, 0, 1, 2, 10, 3}, {0, 0, 1, 2, 10, 3}}};
    region.terrain.tile(0, 63, 2) = {.height = -40, .overlayId = 16, .underlayId = 174,
                                     .settings = 3, .overlayShape = 7, .overlayRotation = 2};
    region.terrain.tile(1, 63, 2).height = -280;
    region.terrain.tile(2, 63, 2).height = -280;
    region.terrain.tile(3, 63, 2).height = -2320;
    return region;
}

void checkVersionedMap(const Cache& cache, const eld::archive::Archive& versionList, std::uint16_t file)
{
    const auto maps = cache.open(IndexId::Maps);
    const auto payload = maps.get(file).getBytes(CompressionState::Compressed);
    const auto versions = std::span(versionList.get("map_version").payload);
    const auto checksums = std::span(versionList.get("map_crc").payload);
    REQUIRE(payload.size() > 2);
    REQUIRE(versions.size() >= (std::size_t{file} + 1) * 2);
    REQUIRE(checksums.size() >= (std::size_t{file} + 1) * 4);
    CHECK(ByteReader(std::span(payload).last(2)).readU16() == 1);
    CHECK(ByteReader(versions.subspan(std::size_t{file} * 2, 2)).readU16() == 1);
    CHECK(ByteReader(checksums.subspan(std::size_t{file} * 4, 4)).readU32() ==
          crc32_z(0, payload.data(), payload.size() - 2));
}

void checkTablePrefix(std::span<const std::uint8_t> actual, std::span<const std::uint8_t> original)
{
    REQUIRE(actual.size() >= original.size());
    CHECK(std::ranges::equal(actual.first(original.size()), original));
}

} // namespace

TEST_CASE("Native region registration publishes adjacent authored regions and preserves the parent")
{
    const CacheFixture fixture;
    const Cache base(fixture.base);
    auto originalFiles = base.open(IndexId::Maps);
    const Bytes originalTerrain(eld::map::RegionTileCount, 0);
    ByteWriter originalChecksums;
    originalChecksums.writeU32(storeOriginalMap(originalFiles, 0, originalTerrain));
    originalChecksums.writeU32(storeOriginalMap(originalFiles, 1, {0}));
    fixture.resizeMapIndex(4);
    const Bytes originalIndex{1, 2, 0, 0, 0, 1, 23};
    const Bytes originalVersions{0x12, 0x34, 0x12, 0x34};
    fixture.writeVersionList(originalIndex, originalVersions, originalChecksums.data());
    auto models = base.open(IndexId::Models);
    REQUIRE(models.create({{7, 8}, CompressionType::None}) == 0);
    const auto originalData = contents(fixture.base / "main_file_cache.dat");
    const auto originalMapSlots = contents(fixture.base / "main_file_cache.idx4");

    auto regions = std::array{authored(2, 2), authored(3, 2)};
    regions[0].shouldPreload = true;
    regions[1].locations.clear();
    regions[1].terrain.tile(0, 0, 2).underlayId = 22;
    PlacementRevisions revisions(fixture.workspace, fixture.base);
    const auto revision = revisions.registerRegions(regions, Spawn);
    fixture.checkPublication(revision, 1);
    CHECK(contents(fixture.base / "main_file_cache.dat") == originalData);
    CHECK(contents(fixture.base / "main_file_cache.idx4") == originalMapSlots);

    const PlacementRevisions reopened(fixture.workspace, fixture.base);
    REQUIRE(reopened.revision() == revision);
    CHECK(contents(fixture.workspace / revision / "spawn.txt") == "130 131 0\n");
    const Cache cold(reopened.cache());
    const MapLoader map(cold);
    CHECK(map.listIds() == std::vector<std::uint16_t>{Original, West, East});
    REQUIRE(map.findEntry(West));
    CHECK(map.findEntry(West)->shouldPreload);
    CHECK(map.findEntry(West)->terrainFileId == 4);
    CHECK(map.findEntry(West)->locationFileId == 5);
    REQUIRE(map.findEntry(East));
    CHECK(map.findEntry(East)->terrainFileId == 6);
    CHECK(map.findEntry(East)->locationFileId == 7);
    CHECK(map.terrain(West).tiles == regions[0].terrain.tiles);
    CHECK(map.terrain(East).tiles == regions[1].terrain.tiles);
    CHECK(map.locations(West) == regions[0].locations);
    CHECK(map.locations(East).empty());
    CHECK(map.terrainPayload(Original) == originalTerrain);
    CHECK(map.locations(Original).empty());
    const auto maps = cold.open(IndexId::Maps);
    for (const auto id : {0, 1}) {
        CHECK(maps.get(id).getBytes(CompressionState::Compressed) ==
              originalFiles.get(id).getBytes(CompressionState::Compressed));
    }
    CHECK_FALSE(maps.contains(2));
    CHECK_FALSE(maps.contains(3));
    CHECK(cold.open(IndexId::Models).get(0).getBytes() == Bytes{7, 8});

    const auto tables = eld::archive::load(cold.open(IndexId::Config), 5);
    CHECK(tables.get("unrelated").payload == Bytes{5, 3, 9});
    checkTablePrefix(tables.get("map_index").payload, originalIndex);
    checkTablePrefix(tables.get("map_version").payload, originalVersions);
    checkTablePrefix(tables.get("map_crc").payload, originalChecksums.data());
    for (const auto id : {4, 5, 6, 7}) {
        checkVersionedMap(cold, tables, id);
    }
}

TEST_CASE("Native region registration rejects duplicates and malformed authored data")
{
    const CacheFixture fixture;
    PlacementRevisions revisions(fixture.workspace, fixture.base);
    auto region = authored(2, 2);
    CHECK_THROWS_AS(revisions.registerRegions({}, Spawn), std::invalid_argument);
    CHECK_THROWS_AS(revisions.registerRegions(std::array{region, region}, Spawn), std::invalid_argument);
    const TilePosition invalidSpawn{std::numeric_limits<int>::min(), Spawn.y, Spawn.plane};
    CHECK_THROWS_AS(revisions.registerRegions(std::span(&region, 1), invalidSpawn), std::invalid_argument);
    auto invalid = region;
    invalid.regionY = 256;
    CHECK_THROWS_AS(revisions.registerRegions(std::span(&invalid, 1), Spawn), std::invalid_argument);
    invalid = region;
    invalid.terrain.tile(0, 0, 0).height = -8;
    CHECK_THROWS_AS(revisions.registerRegions(std::span(&invalid, 1), Spawn), std::invalid_argument);
    invalid = region;
    invalid.locations.push_back({0, 0, 0, 0, 10, 0});
    CHECK_THROWS_AS(revisions.registerRegions(std::span(&invalid, 1), Spawn), std::invalid_argument);
    invalid.locations = {{32767, 0, 0, 0, 10, 0}};
    CHECK_THROWS_AS(revisions.registerRegions(std::span(&invalid, 1), Spawn), std::invalid_argument);
    fixture.checkPublication({}, 0);

    const auto first = revisions.registerRegions(std::span(&region, 1), Spawn);
    PlacementRevisions reopened(fixture.workspace, fixture.base);
    CHECK_THROWS_AS(reopened.registerRegions(std::span(&region, 1)), std::invalid_argument);
    fixture.checkPublication(first, 1);
}

TEST_CASE("Native region registration checks file allocation boundaries and discards partial staging")
{
    const CacheFixture fixture;
    const auto region = authored(2, 2);
    constexpr std::size_t ExistingSlots = 65534;
    SECTION("The last two 16-bit IDs are usable") {
        fixture.resizeMapIndex(ExistingSlots);
        PlacementRevisions revisions(fixture.workspace, fixture.base);
        const auto revision = revisions.registerRegions(std::span(&region, 1), Spawn);
        const Cache cold(fixture.workspace / revision / "cache");
        const MapLoader maps(cold);
        const auto* entry = maps.findEntry(West);
        REQUIRE(entry);
        CHECK(entry->terrainFileId == 65534);
        CHECK(entry->locationFileId == 65535);
        CHECK(maps.terrain(West).tiles == region.terrain.tiles);
        CHECK(maps.locations(West) == region.locations);
        const auto tables = eld::archive::load(cold.open(IndexId::Config), 5);
        checkVersionedMap(cold, tables, 65534);
        checkVersionedMap(cold, tables, 65535);

        PlacementRevisions reopened(fixture.workspace, fixture.base);
        const auto next = authored(3, 2);
        CHECK_THROWS_AS(reopened.registerRegions(std::span(&next, 1)), std::runtime_error);
        fixture.checkPublication(revision, 1);
    }
    SECTION("One available ID cannot publish half a region") {
        fixture.resizeMapIndex(ExistingSlots + 1);
        const auto originalData = contents(fixture.base / "main_file_cache.dat");
        const auto originalMapSlots = contents(fixture.base / "main_file_cache.idx4");
        PlacementRevisions revisions(fixture.workspace, fixture.base);
        CHECK_THROWS_AS(revisions.registerRegions(std::span(&region, 1), Spawn), std::runtime_error);
        fixture.checkPublication({}, 0);
        CHECK(contents(fixture.base / "main_file_cache.dat") == originalData);
        CHECK(contents(fixture.base / "main_file_cache.idx4") == originalMapSlots);
    }
}

TEST_CASE("Native region registration rejects malformed metadata and reserved file IDs")
{
    const CacheFixture fixture;
    const auto region = authored(2, 2);
    SECTION("Truncated map index") {
        fixture.writeVersionList({1, 2}, {}, {});
    }
    SECTION("Truncated version table") {
        fixture.writeVersionList({}, {1}, {});
    }
    SECTION("Truncated CRC table") {
        fixture.writeVersionList({}, {}, {1, 2, 3});
    }
    SECTION("Map metadata reserves the next append ID") {
        fixture.writeVersionList({}, {0, 1}, {});
    }
    SECTION("The map index reserves the next append ID") {
        fixture.writeVersionList({1, 2, 0, 0, 0, 1, 1}, {}, {});
    }
    PlacementRevisions revisions(fixture.workspace, fixture.base);
    CHECK_THROWS_AS(revisions.registerRegions(std::span(&region, 1), Spawn), std::runtime_error);
    fixture.checkPublication({}, 0);
}

TEST_CASE("Native region registration preserves the published head when a stale session tries to publish")
{
    const CacheFixture fixture;
    const auto west = authored(2, 2);
    const auto north = authored(2, 3);
    PlacementRevisions first(fixture.workspace, fixture.base);
    PlacementRevisions stale(fixture.workspace, fixture.base);
    const auto parent = first.registerRegions(std::span(&west, 1), Spawn);
    CHECK_THROWS_AS(stale.registerRegions(std::span(&north, 1), Spawn), std::runtime_error);
    fixture.checkPublication(parent, 1);

    PlacementRevisions head(fixture.workspace, fixture.base);
    const auto child = head.registerRegions(std::span(&north, 1));
    PlacementRevisions oldParent(fixture.workspace, fixture.base, parent);
    CHECK_THROWS_AS(oldParent.registerRegions(std::span(&north, 1)), std::runtime_error);
    fixture.checkPublication(child, 2);
    CHECK(contents(fixture.workspace / child / "spawn.txt") ==
          contents(fixture.workspace / parent / "spawn.txt"));
    CHECK(MapLoader(Cache(fixture.workspace / parent / "cache")).listIds() == std::vector<std::uint16_t>{West});
    const MapLoader maps{Cache(fixture.workspace / child / "cache")};
    CHECK(maps.listIds() == std::vector<std::uint16_t>{West, North});
    CHECK(maps.terrain(West).tiles == west.terrain.tiles);
    CHECK(maps.terrain(North).tiles == north.terrain.tiles);
    CHECK(maps.locations(North) == north.locations);
}
