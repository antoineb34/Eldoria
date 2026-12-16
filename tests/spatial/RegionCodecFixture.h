#pragma once

#include <array>
#include <utility>

#include "region/RegionDecoder.h"
#include "region/RegionEncoder.h"

namespace region_fixture {

inline auto decodeTerrain(std::span<const std::uint8_t> terrain, eld::assets::region::RegionId id)
{
    constexpr std::array<std::uint8_t, 1> noLocations{0};
    return eld::assets::region::RegionDecoder{}.decode(id, terrain, noLocations);
}

inline auto decodeLocations(std::span<const std::uint8_t> locations)
{
    static constexpr std::array<std::uint8_t, eld::assets::region::Region::TileCount> implicit{};
    return eld::assets::region::RegionDecoder{}.decode(0, implicit, locations).locations;
}

inline auto encodeLocations(std::vector<eld::assets::region::Region::Location> locations)
{
    return eld::assets::region::RegionEncoder{}.encode({.locations = std::move(locations)}).locations;
}

}
