#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "map/TerrainData.h"

namespace eld::map {

class TerrainEncoder {
public:
    // Heights use signed native cache units. A higher source layer
    // is measured relative to the native height of the layer below.
    static std::optional<std::uint8_t> explicitStep(int height, int lowerHeight);

    // Build a native stream from the tiles of a new region.
    std::vector<std::uint8_t> encode(const TerrainData& terrain, std::uint16_t regionId) const;

    // Rewrite changed fields in a native stream. Retain untouched tags,
    // including procedural height terminators and redundant tags.
    std::vector<std::uint8_t> encode(
        std::span<const std::uint8_t> original, const TerrainData& edited,
        std::uint16_t regionId) const;
};

} // namespace eld::map
