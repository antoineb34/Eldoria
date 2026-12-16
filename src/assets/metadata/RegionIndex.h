#pragma once

#include <cstdint>
#include <stdexcept>
#include <utility>
#include <vector>

namespace eld::assets::metadata {

struct RegionIndexEntry {
  std::uint16_t regionId = 0;
  std::uint16_t terrainFileId = 0;
  std::uint16_t locationFileId = 0;
  bool shouldPreload = false;

  // Validate authored values before narrowing them to native fields.
  static RegionIndexEntry fromCoordinates(std::int64_t regionX, std::int64_t regionY,
                                       std::int64_t terrainFileId, std::int64_t locationFileId,
                                       bool shouldPreload = false) {
    if (!std::in_range<std::uint8_t>(regionX) || !std::in_range<std::uint8_t>(regionY)) {
      throw std::invalid_argument("Region index region coordinates must be in [0, 255]");
    }
    if (!std::in_range<std::uint16_t>(terrainFileId) || !std::in_range<std::uint16_t>(locationFileId)) {
      throw std::invalid_argument("Region index file IDs must be in [0, 65535]");
    }
    return {
        static_cast<std::uint16_t>((regionX << 8) | regionY),
        static_cast<std::uint16_t>(terrainFileId),
        static_cast<std::uint16_t>(locationFileId),
        shouldPreload
    };
  }

  int regionX() const { return static_cast<int>(regionId >> 8); }

  int regionY() const { return static_cast<int>(regionId & 0xFFu); }

  bool operator==(const RegionIndexEntry&) const = default;
};

struct RegionIndex {
  std::vector<RegionIndexEntry> entries;

  // Decoded entries are sorted by region ID.
  const RegionIndexEntry* find(std::uint16_t id) const;
};

} // namespace eld::assets::metadata
