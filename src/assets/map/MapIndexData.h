#pragma once

#include <cstdint>
#include <stdexcept>
#include <utility>
#include <vector>

namespace eld::cache { class Cache; }

namespace eld::map {

struct MapIndexEntry {
  std::uint16_t regionId = 0;
  std::uint16_t terrainFileId = 0;
  std::uint16_t locationFileId = 0;
  bool shouldPreload = false;

  // Validate authored values before narrowing them to native fields.
  static MapIndexEntry fromCoordinates(std::int64_t regionX, std::int64_t regionY,
                                       std::int64_t terrainFileId, std::int64_t locationFileId,
                                       bool shouldPreload = false) {
    if (!std::in_range<std::uint8_t>(regionX) || !std::in_range<std::uint8_t>(regionY)) {
      throw std::invalid_argument("Map index region coordinates must be in [0, 255]");
    }
    if (!std::in_range<std::uint16_t>(terrainFileId) || !std::in_range<std::uint16_t>(locationFileId)) {
      throw std::invalid_argument("Map index file IDs must be in [0, 65535]");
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

  bool operator==(const MapIndexEntry&) const = default;
};

struct MapIndexData {
  std::vector<MapIndexEntry> entries;

  // Decoded entries are sorted by region ID.
  const MapIndexEntry* find(std::uint16_t id) const;
};

MapIndexData readMapIndex(const eld::cache::Cache& cache);

} // namespace eld::map
