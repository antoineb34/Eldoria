#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "cache/Cache.h"
#include "map/LocationSpawnDecoder.h"
#include "map/MapIndexData.h"
#include "map/MapLocationData.h"
#include "map/TerrainData.h"
#include "map/TerrainDecoder.h"

namespace eld::map {

// Retains a map store for one cache revision. The Cache used to construct it
// may go out of scope, while the revision's files must remain available for
// lazy loads. Returned references and entry pointers are owned by the loader.
class MapLoader {
public:
    explicit MapLoader(
        const eld::cache::Cache& cache
    );

    const TerrainData& terrain(
        std::uint16_t regionId
    ) const;

    // Uncompressed native 317 stream, including any implicit height tags.
    std::vector<std::uint8_t> terrainPayload(std::uint16_t regionId) const;

    const MapLocationData& locations(
        std::uint16_t regionId
    ) const;

    std::vector<std::uint16_t> listIds() const;

    bool contains(
        std::uint16_t regionId
    ) const;

    std::size_t count() const;

    const MapIndexEntry* findEntry(
        std::uint16_t regionId
    ) const;

    const std::vector<MapIndexEntry>& entries() const;

private:
    static constexpr auto CacheIndex =
        eld::cache::IndexId::Maps;

    static constexpr auto ConfigIndex =
        eld::cache::IndexId::Config;

    static constexpr std::uint16_t
        VersionListArchiveId = 5;

    static constexpr std::string_view
        MapIndexFile = "map_index";

    static MapIndexData readMapIndex(
        const eld::cache::Cache& cache
    );

    const MapIndexEntry& requireEntry(
        std::uint16_t regionId
    ) const;

    TerrainData loadTerrain(std::uint16_t regionId) const;

    MapLocationData loadLocations(
        const MapIndexEntry& entry
    ) const;

    eld::cache::Store maps_;
    MapIndexData index_;

    TerrainDecoder terrainDecoder_;
    LocationSpawnDecoder locationDecoder_;

    mutable std::unordered_map<
        std::uint16_t,
        TerrainData
    > terrainCache_;

    mutable std::unordered_map<
        std::uint16_t,
        MapLocationData
    > locationCache_;
};

}
