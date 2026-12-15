#include <catch2/catch_test_macros.hpp>

#include <array>
#include <stdexcept>
#include <vector>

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
