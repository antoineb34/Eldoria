#include <catch2/catch_test_macros.hpp>

#include "RegionCodecFixture.h"

#include <array>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "archive/ArchiveHashes.h"
#include "binary/ByteWriter.h"
#include "metadata/RegionIndexDecoder.h"
#include "metadata/RegionIndexEncoder.h"
#include "region/RegionDecoder.h"
#include "region/RegionEncoder.h"
#include "region/RegionStore.h"

using namespace eld::assets::metadata;
using eld::assets::region::Region;
using eld::assets::region::RegionStore;

TEST_CASE("Native map index records round trip at field boundaries")
{
    const auto southwest = RegionIndexEntry::fromCoordinates(0, 0, 0, 65535);
    const auto northeast = RegionIndexEntry::fromCoordinates(255, 255, 65535, 0, true);
    const auto asymmetric = RegionIndexEntry::fromCoordinates(0x12, 0x34, 0x5678, 0x9abc, true);
    const RegionIndexEncoder encoder;
    const RegionIndexDecoder decoder;

    const auto bytes = encoder.encode({{northeast, southwest, asymmetric}});
    const std::vector<std::uint8_t> expected{
        0xff, 0xff, 0xff, 0xff, 0, 0, 1,
        0, 0, 0, 0, 0xff, 0xff, 0,
        0x12, 0x34, 0x56, 0x78, 0x9a, 0xbc, 1
    };
    CHECK(bytes == expected);

    const auto decoded = decoder.decode(bytes);
    CHECK(decoded.entries == std::vector<RegionIndexEntry>{southwest, asymmetric, northeast});
    CHECK(asymmetric.regionX() == 0x12);
    CHECK(asymmetric.regionY() == 0x34);
    CHECK(decoder.decode(encoder.encode(decoded)).entries == decoded.entries);
}

TEST_CASE("Native map index rejects invalid coordinates, IDs and records")
{
    CHECK_THROWS_AS(RegionIndexEntry::fromCoordinates(-1, 0, 0, 0), std::invalid_argument);
    CHECK_THROWS_AS(RegionIndexEntry::fromCoordinates(256, 0, 0, 0), std::invalid_argument);
    CHECK_THROWS_AS(RegionIndexEntry::fromCoordinates(0, -1, 0, 0), std::invalid_argument);
    CHECK_THROWS_AS(RegionIndexEntry::fromCoordinates(0, 256, 0, 0), std::invalid_argument);
    CHECK_THROWS_AS(RegionIndexEntry::fromCoordinates(0, 0, -1, 0), std::invalid_argument);
    CHECK_THROWS_AS(RegionIndexEntry::fromCoordinates(0, 0, 65536, 0), std::invalid_argument);
    CHECK_THROWS_AS(RegionIndexEntry::fromCoordinates(0, 0, 0, -1), std::invalid_argument);
    CHECK_THROWS_AS(RegionIndexEntry::fromCoordinates(0, 0, 0, 65536), std::invalid_argument);

    const RegionIndexEncoder encoder;
    const RegionIndexDecoder decoder;
    const auto first = RegionIndexEntry::fromCoordinates(1, 2, 3, 4);
    const auto second = RegionIndexEntry::fromCoordinates(2, 1, 3, 4);
    const auto duplicate = RegionIndexEntry::fromCoordinates(1, 2, 5, 6);
    CHECK(encoder.encode({}).empty());
    CHECK_THROWS_AS(encoder.encode({{first, second, duplicate}}), std::invalid_argument);

    CHECK(decoder.decode({}).entries.empty());
    CHECK_THROWS_AS(decoder.decode(std::array<std::uint8_t, 6>{}), std::runtime_error);
    const std::array<std::uint8_t, 14> duplicateRecords{
        1, 2, 0, 3, 0, 4, 0,
        1, 2, 0, 5, 0, 6, 1
    };
    CHECK_THROWS_AS(decoder.decode(duplicateRecords), std::runtime_error);
}

TEST_CASE("Native location encoding preserves placement order and duplicates")
{
    const std::vector<Region::Location> spawns{
        {0, 0, {0, 0}, 10, 0},
        {0, 0, {0, 0}, 10, 0},
        {0, 0, {0, 0}, 2, 3},
        {0, 0, {1, 62}, 0, 1},
        {0, 0, {3, 61}, 1, 2},
        {32767, 3, {63, 63}, 63, 3},
        {65534, 1, {0, 0}, 10, 0},
        {65535, 0, {0, 0}, 4, 0}
    };
    const std::vector<std::uint8_t> expected{
        1, 1, 40, 1, 40, 1, 11, 127, 1, 0x80, 0x80, 6, 0,
        0xff, 0xff, 0xc0, 0, 0xff, 0,
        0xff, 0xff, 0x90, 1, 40, 0,
        1, 1, 16, 0, 0
    };
    CHECK(region_fixture::encodeLocations(spawns) == expected);
    CHECK(region_fixture::decodeLocations(region_fixture::encodeLocations(spawns)) == spawns);
    CHECK(region_fixture::encodeLocations({}) == std::vector<std::uint8_t>{0});
    CHECK(region_fixture::decodeLocations(region_fixture::encodeLocations({})).empty());
}

TEST_CASE("Native location encoding rejects invalid fields and deltas")
{
    const Region::Location origin{0, 0, {0, 0}, 0, 0};
    CHECK_THROWS_AS(region_fixture::encodeLocations({{0, 4, {0, 0}, 0, 0}}), std::invalid_argument);
    CHECK_THROWS_AS(region_fixture::encodeLocations({{0, 0, {64, 0}, 0, 0}}), std::invalid_argument);
    CHECK_THROWS_AS(region_fixture::encodeLocations({{0, 0, {-1, 0}, 0, 0}}), std::invalid_argument);
    CHECK_THROWS_AS(region_fixture::encodeLocations({{0, 0, {0, -1}, 0, 0}}), std::invalid_argument);
    CHECK_THROWS_AS(region_fixture::encodeLocations({{0, 0, {0, 64}, 0, 0}}), std::invalid_argument);
    CHECK_THROWS_AS(region_fixture::encodeLocations({{0, 0, {0, 0}, 64, 0}}), std::invalid_argument);
    CHECK_THROWS_AS(region_fixture::encodeLocations({{0, 0, {0, 0}, 0, 4}}), std::invalid_argument);
    CHECK_THROWS_AS(region_fixture::encodeLocations({{32767, 0, {0, 0}, 0, 0}}), std::invalid_argument);
    CHECK_THROWS_AS(region_fixture::encodeLocations({origin, {32768, 0, {0, 0}, 0, 0}}), std::invalid_argument);
    CHECK_THROWS_AS(region_fixture::encodeLocations({{1, 0, {0, 0}, 0, 0}, origin}), std::invalid_argument);
    CHECK_THROWS_AS(region_fixture::encodeLocations({{0, 0, {1, 0}, 0, 0}, origin}), std::invalid_argument);
}

TEST_CASE("Native location decoding rejects out-of-range packed positions and malformed streams")
{
    const std::vector<std::vector<std::uint8_t>> malformed{
        {},
        {0, 0},                           // Trailing data.
        {0x80},                           // Truncated smart.
        {1, 1},                           // Missing attributes.
        {1, 1, 0},                        // Missing position terminator.
        {1, 1, 0, 0},                     // Missing ID terminator.
        {1, 0xc0, 1, 0, 0, 0},            // First packed position is 16384.
        {1, 0xc0, 0, 0, 2, 0, 0, 0},      // Advance from 16383 to 16384.
        {0xff, 0xff, 0, 0xff, 0xff, 0, 3, 0, 0} // ID 65536, even without placements.
    };
    for (const auto& bytes : malformed) {
        CAPTURE(bytes);
        CHECK_THROWS_AS(region_fixture::decodeLocations(bytes), std::runtime_error);
    }
}

namespace {

struct MapCacheFixture {
    MapCacheFixture()
    {
        auto pattern = (std::filesystem::temp_directory_path() / "eldoria-map-codecs-XXXXXX").string();
        const auto* created = ::mkdtemp(pattern.data());
        REQUIRE(created);
        root = created;
        for (const auto* extension : {"dat", "idx0", "idx1", "idx2", "idx3", "idx4"}) {
            std::ofstream file(root / (std::string("main_file_cache.") + extension), std::ios::binary);
            REQUIRE(file);
        }
    }

    ~MapCacheFixture()
    {
        std::error_code ignored;
        std::filesystem::remove_all(root, ignored);
    }

    std::filesystem::path root;
};

void writeMapIndex(eld::cache::Store config, const RegionIndex& index)
{
    using eld::binary::CompressionType;
    const auto bytes = RegionIndexEncoder{}.encode(index);
    constexpr std::uint32_t FileTableSize = 2 + 4 + 3 + 3;
    const auto archiveSize = FileTableSize + static_cast<std::uint32_t>(bytes.size());
    eld::binary::ByteWriter archive;
    archive.writeU24(archiveSize);
    archive.writeU24(archiveSize);
    archive.writeU16(1);
    archive.writeU32(eld::archive::hashName("map_index"));
    archive.writeU24(bytes.size());
    archive.writeU24(bytes.size());
    archive.writeBytes(bytes);
    for (int id = 0; id < 5; ++id) {
        config.create({{0}, CompressionType::None});
    }
    REQUIRE(config.create({archive.takeData(), CompressionType::None}) == 5);
}

} // namespace

TEST_CASE("Region encoding round trips all native tile fields and ordered placements")
{
    const std::vector<std::uint8_t> implicit(Region::TileCount, 0);
    const std::array<std::uint8_t, 1> emptyLocations{0};
    constexpr std::uint16_t RegionKey = 0xfe01;
    const eld::assets::region::RegionDecoder decoder;
    auto data = decoder.decode(RegionKey, implicit, emptyLocations);
    REQUIRE(data.id == RegionKey);
    REQUIRE(data.locations.empty());

    data.tile(0, {9, 3}) = {-2040, 174, 255, 11, 3, 0x20};
    data.tile(1, {9, 3}) = {-2280, 1, 0, 2, 1, 0x1f};
    data.tile(2, {9, 3}) = {-2280, 0, 4, 0, 2, 0x08};
    data.tile(3, {9, 3}) = {-4320, 7, 13, 5, 0, 0};
    data.tile(3, {63, 63}).shape = 7;
    data.locations = {
        {1, 0, {3, 63}, 11, 3},
        {1, 0, {3, 63}, 11, 3},
        {1, 0, {3, 63}, 2, 0},
        {1, 2, {1, 9}, 6, 2},
        {130, 3, {63, 63}, 63, 1},
    };

    const auto payloads = eld::assets::region::RegionEncoder{}.encode(data);
    CHECK(decoder.decode(data.id, payloads.terrain, payloads.locations) == data);
    CHECK_THROWS_AS(decoder.decode(data.id, payloads.terrain, {}), std::runtime_error);
    CHECK_THROWS_AS(decoder.decode(data.id, {}, payloads.locations), std::runtime_error);
}

TEST_CASE("RegionStore owns decoded data for newly encoded native cache regions")
{
    using eld::binary::CompressionType;
    const MapCacheFixture fixture;
    const eld::cache::Cache cache(fixture.root);
    auto store = cache.open(eld::cache::IndexId::Maps);
    constexpr std::uint16_t RegionKey = 0xfe01;
    Region data{.id = RegionKey};
    data.tile(0, {0, 0}) = {.height = -16, .underlay = 23};
    data.tile(1, {0, 0}).height = -256;
    data.tile(2, {0, 0}).height = -496;
    data.tile(3, {0, 0}).height = -496;
    data.locations = {{1, 3, {63, 63}, 10, 3}, {1, 3, {63, 63}, 10, 3}};
    auto payloads = eld::assets::region::RegionEncoder{}.encode(data);
    const auto terrainId = store.create({std::move(payloads.terrain), CompressionType::Gzip});
    const auto locationId = store.create({std::move(payloads.locations), CompressionType::Gzip});
    const auto entry = RegionIndexEntry::fromCoordinates(254, 1, terrainId, locationId, true);
    const auto adjacent = RegionIndexEntry::fromCoordinates(255, 1, terrainId, locationId);
    writeMapIndex(cache.open(eld::cache::IndexId::Config), {{adjacent, entry}});

    const RegionStore regions{eld::cache::Cache(fixture.root)};
    CHECK(regions.listIds() == std::vector<std::uint16_t>{RegionKey, adjacent.regionId});
    CHECK(regions.count() == 2);
    CHECK(regions.contains(RegionKey));
    CHECK_FALSE(regions.contains(0));
    CHECK_THROWS_AS(regions.read(0), std::out_of_range);
    const auto loaded = regions.read(RegionKey);
    CHECK(*loaded == data);
    data.id = adjacent.regionId;
    CHECK(*regions.read(adjacent.regionId) == data);
    CHECK(regions.read(RegionKey) == loaded);
}
