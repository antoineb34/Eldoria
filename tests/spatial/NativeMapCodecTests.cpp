#include <catch2/catch_test_macros.hpp>

#include <array>
#include <stdexcept>
#include <vector>

#include "map/LocationSpawnDecoder.h"
#include "map/LocationSpawnEncoder.h"
#include "map/MapIndexDecoder.h"
#include "map/MapIndexEncoder.h"

using namespace eld::map;

TEST_CASE("Native map index records round trip at field boundaries")
{
    const auto southwest = MapIndexEntry::fromCoordinates(0, 0, 0, 65535);
    const auto northeast = MapIndexEntry::fromCoordinates(255, 255, 65535, 0, true);
    const auto asymmetric = MapIndexEntry::fromCoordinates(0x12, 0x34, 0x5678, 0x9abc, true);
    const MapIndexEncoder encoder;
    const MapIndexDecoder decoder;

    const auto bytes = encoder.encode({{northeast, southwest, asymmetric}});
    const std::vector<std::uint8_t> expected{
        0xff, 0xff, 0xff, 0xff, 0, 0, 1,
        0, 0, 0, 0, 0xff, 0xff, 0,
        0x12, 0x34, 0x56, 0x78, 0x9a, 0xbc, 1
    };
    CHECK(bytes == expected);

    const auto decoded = decoder.decode(bytes);
    CHECK(decoded.entries == std::vector<MapIndexEntry>{southwest, asymmetric, northeast});
    CHECK(asymmetric.regionX() == 0x12);
    CHECK(asymmetric.regionY() == 0x34);
    CHECK(decoder.decode(encoder.encode(decoded)).entries == decoded.entries);
}

TEST_CASE("Native map index rejects invalid coordinates, IDs and records")
{
    CHECK_THROWS_AS(MapIndexEntry::fromCoordinates(-1, 0, 0, 0), std::invalid_argument);
    CHECK_THROWS_AS(MapIndexEntry::fromCoordinates(256, 0, 0, 0), std::invalid_argument);
    CHECK_THROWS_AS(MapIndexEntry::fromCoordinates(0, -1, 0, 0), std::invalid_argument);
    CHECK_THROWS_AS(MapIndexEntry::fromCoordinates(0, 256, 0, 0), std::invalid_argument);
    CHECK_THROWS_AS(MapIndexEntry::fromCoordinates(0, 0, -1, 0), std::invalid_argument);
    CHECK_THROWS_AS(MapIndexEntry::fromCoordinates(0, 0, 65536, 0), std::invalid_argument);
    CHECK_THROWS_AS(MapIndexEntry::fromCoordinates(0, 0, 0, -1), std::invalid_argument);
    CHECK_THROWS_AS(MapIndexEntry::fromCoordinates(0, 0, 0, 65536), std::invalid_argument);

    const MapIndexEncoder encoder;
    const MapIndexDecoder decoder;
    const auto first = MapIndexEntry::fromCoordinates(1, 2, 3, 4);
    const auto second = MapIndexEntry::fromCoordinates(2, 1, 3, 4);
    const auto duplicate = MapIndexEntry::fromCoordinates(1, 2, 5, 6);
    CHECK_THROWS_AS(encoder.encode({}), std::invalid_argument);
    CHECK_THROWS_AS(encoder.encode({{first, second, duplicate}}), std::invalid_argument);

    CHECK_THROWS_AS(decoder.decode({}), std::runtime_error);
    CHECK_THROWS_AS(decoder.decode(std::array<std::uint8_t, 6>{}), std::runtime_error);
    const std::array<std::uint8_t, 14> duplicateRecords{
        1, 2, 0, 3, 0, 4, 0,
        1, 2, 0, 5, 0, 6, 1
    };
    CHECK_THROWS_AS(decoder.decode(duplicateRecords), std::runtime_error);
}

TEST_CASE("Native location encoding preserves placement order and duplicates")
{
    const MapLocationData spawns{
        {0, 0, 0, 0, 10, 0},
        {0, 0, 0, 0, 10, 0},
        {0, 0, 0, 0, 2, 3},
        {0, 0, 1, 62, 0, 1},
        {0, 0, 3, 61, 1, 2},
        {32767, 3, 63, 63, 63, 3},
        {65534, 1, 0, 0, 10, 0},
        {65535, 0, 0, 0, 4, 0}
    };
    const std::vector<std::uint8_t> expected{
        1, 1, 40, 1, 40, 1, 11, 127, 1, 0x80, 0x80, 6, 0,
        0xff, 0xff, 0xc0, 0, 0xff, 0,
        0xff, 0xff, 0x90, 1, 40, 0,
        1, 1, 16, 0, 0
    };
    const LocationSpawnEncoder encoder;
    const LocationSpawnDecoder decoder;
    CHECK(encoder.encode(spawns) == expected);
    CHECK(decoder.decode(encoder.encode(spawns)) == spawns);
    CHECK(encoder.encode({}) == std::vector<std::uint8_t>{0});
    CHECK(decoder.decode(encoder.encode({})).empty());
}

TEST_CASE("Native location encoding rejects invalid fields and deltas")
{
    const LocationSpawnEncoder encoder;
    const MapLocationSpawn origin{0, 0, 0, 0, 0, 0};
    CHECK_THROWS_AS(encoder.encode({{0, 4, 0, 0, 0, 0}}), std::invalid_argument);
    CHECK_THROWS_AS(encoder.encode({{0, 0, 64, 0, 0, 0}}), std::invalid_argument);
    CHECK_THROWS_AS(encoder.encode({{0, 0, 0, 64, 0, 0}}), std::invalid_argument);
    CHECK_THROWS_AS(encoder.encode({{0, 0, 0, 0, 64, 0}}), std::invalid_argument);
    CHECK_THROWS_AS(encoder.encode({{0, 0, 0, 0, 0, 4}}), std::invalid_argument);
    CHECK_THROWS_AS(encoder.encode({{32767, 0, 0, 0, 0, 0}}), std::invalid_argument);
    CHECK_THROWS_AS(encoder.encode({origin, {32768, 0, 0, 0, 0, 0}}), std::invalid_argument);
    CHECK_THROWS_AS(encoder.encode({{1, 0, 0, 0, 0, 0}, origin}), std::invalid_argument);
    CHECK_THROWS_AS(encoder.encode({{0, 0, 1, 0, 0, 0}, origin}), std::invalid_argument);
}

TEST_CASE("Native location decoding rejects out-of-range packed positions and malformed streams")
{
    const LocationSpawnDecoder decoder;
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
        CHECK_THROWS_AS(decoder.decode(bytes), std::runtime_error);
    }
}
