#pragma once

#include <cstddef>
#include <cstdint>

namespace eld::map::detail {

inline constexpr int HeightScale = 8;
inline constexpr int DefaultPlaneStep = 240;

// Signed native height of an implicit ground tile in this region.
int generatedTerrainHeight(std::uint16_t regionId, std::size_t x, std::size_t y);

} // namespace eld::map::detail
