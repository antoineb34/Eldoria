#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>

namespace eld::assets::region {

inline constexpr int HeightScale = 8;
inline constexpr int DefaultPlaneStep = 240;

// Signed native height of an implicit ground tile in this region.
int generatedTerrainHeight(std::uint16_t regionId, std::size_t x, std::size_t y);

std::optional<std::uint8_t> explicitHeightStep(int height, int lowerHeight);

} // namespace eld::assets::region
