#include "world/region/RegionLoader.h"

#include <algorithm>
#include <array>
#include <optional>
#include <utility>

#include "world/CollisionBuilder.h"
#include "world/World.h"
#include "world/location/LocationLoader.h"

namespace eld::world {

namespace {

using eld::region::RegionData;
using eld::region::TileFlag;

constexpr float CacheHeightScale = -1.0f / 128.0f;
constexpr auto Size = Terrain::Size;
static_assert(Size == RegionData::Size && Region::PlaneCount == RegionData::LevelCount);

std::optional<FloorId> floorId(std::uint8_t id) {
    if (id == 0) {
        return std::nullopt;
    }
    return static_cast<FloorId>(id - 1);
}

std::uint8_t scenePlane(std::size_t level, const RegionData& terrain, RegionData::Position position) {
    return static_cast<std::uint8_t>(level > 0 && terrain.tile(1, position).hasFlag(TileFlag::Bridge)
        ? level - 1 : level);
}

TileFlags flags(const RegionData::Tile& tile) {
    return {
        .solid = tile.hasFlag(TileFlag::Solid),
        .bridge = tile.hasFlag(TileFlag::Bridge),
        .roof = tile.hasFlag(TileFlag::Roof),
        .forceLevelZero = tile.hasFlag(TileFlag::ForceLevelZero),
        .lowMemoryHidden = tile.hasFlag(TileFlag::LowMemoryHidden),
        .unknown20 = tile.hasFlag(TileFlag::Unknown20),
    };
}

const RegionData* neighborAt(const eld::region::RegionStore& regions, const TerrainSource& source,
                             RegionCoord center, int dx, int dy) {
    const auto id = World::regionId({center.x + dx, center.y + dy});
    if (id && regions.contains(*id)) {
        return &(source ? source(*id) : regions.read(*id));
    }
    return nullptr;
}

Region::Terrains loadTerrain(const eld::region::RegionStore& regions, const TerrainSource& source,
                             const RegionData& data) {
    const auto center = World::regionCoordFromId(data.id);
    const auto* north = neighborAt(regions, source, center, 0, 1);
    const auto* east = neighborAt(regions, source, center, 1, 0);
    const auto* northeast = neighborAt(regions, source, center, 1, 1);
    const std::array neighbors{std::array{&data, north}, std::array{east, northeast}};

    Region::Terrains terrains;
    for (std::size_t level = 0; level < terrains.size(); ++level) {
        auto& terrain = terrains[level];
        for (int x = 0; x <= Size; ++x) {
            for (int y = 0; y <= Size; ++y) {
                const auto* owner = neighbors[x / Size][y / Size];
                // A missing neighbor leaves the seam clamped to the center's edge.
                const auto& sample = owner ? owner->tile(level, {x % Size, y % Size})
                    : data.tile(level, {std::min(x, Size - 1), std::min(y, Size - 1)});
                terrain.corner({x, y}).height = float(sample.height) * CacheHeightScale;
            }
        }
        for (int x = 0; x < Size; ++x) {
            for (int y = 0; y < Size; ++y) {
                const auto& native = data.tile(level, {x, y});
                auto& tile = terrain.tile({x, y});
                tile.surface = {floorId(native.underlay), floorId(native.overlay), native.shape,
                                static_cast<QuarterTurn>(native.rotation & 3u)};
                tile.flags = flags(native);
                tile.scenePlane = scenePlane(level, data, {x, y});
            }
        }
    }
    return terrains;
}

} // namespace

Region RegionLoader::load(const RegionData& data, const SpawnSource& spawns,
                          const TerrainSource& neighborTerrain) const {
    auto terrains = loadTerrain(regions_, neighborTerrain, data);
    const auto& records = spawns ? spawns(data.id) : data.locations;
    const auto origin = Region::originFor(data.id);
    const LocationLoader loader;
    std::array<std::uint8_t, RegionData::TileCount> wallOffsets;
    wallOffsets.fill(16);
    std::vector<Location> locations;
    locations.reserve(records.size());
    for (const auto& spawn : records) {
        const auto definition = definitions_.find(spawn.definitionId);
        auto& offset = wallOffsets[RegionData::tileIndex(spawn.level, spawn.position)];
        locations.push_back(loader.load(spawn, definition, origin, scenePlane(spawn.level, data, spawn.position),
                                        terrains.at(spawn.level), offset));
        if ((spawn.shape == 0 || spawn.shape == 2) && definition && definition->decorDisplacement != 16) {
            offset = definition->decorDisplacement;
        }
    }

    Region region(data.id, std::move(terrains), std::move(locations));
    // Native footprints extend east and north. A seam wall can contribute one
    // tile in the opposite direction. Borrow only their collision.
    constexpr int maxFootprint = 255;
    constexpr int reach = (maxFootprint - 1 + Size - 1) / Size;
    const auto center = World::regionCoordFromId(data.id);
    for (int dx = -reach; dx <= 1; ++dx) {
        for (int dy = -reach; dy <= 1; ++dy) {
            const auto neighbor = World::regionId({center.x + dx, center.y + dy});
            if (!neighbor || *neighbor == data.id || !regions_.contains(*neighbor)) {
                continue;
            }
            const auto anchor = Region::originFor(*neighbor);
            const auto& neighborRecords = spawns ? spawns(*neighbor) : regions_.read(*neighbor).locations;
            for (const auto& spawn : neighborRecords) {
                const int x = anchor.x + spawn.position.x;
                const int y = anchor.y + spawn.position.y;
                const int reachWest = spawn.shape <= 3 ? 1 : 0;
                const int reachEast = spawn.shape == 10 || spawn.shape == 11 ? maxFootprint - 1 : reachWest;
                if (x + reachEast < origin.x || x - reachWest >= origin.x + Size ||
                    y + reachEast < origin.y || y - reachWest >= origin.y + Size) {
                    continue;
                }
                const auto definition = definitions_.find(spawn.definitionId);
                if (definition && definition->solid && !definition->hollow) {
                    const auto& terrain = neighborTerrain ? neighborTerrain(*neighbor) : regions_.read(*neighbor);
                    CollisionBuilder::addLocation(region.collision, loader.loadClipping(
                        spawn, definition, anchor, scenePlane(spawn.level, terrain, spawn.position)));
                }
            }
        }
    }
    return region;
}

Location RegionLoader::preview(const RegionData::Location& spawn,
                               std::span<const RegionData::Location> otherSpawns, const Region& region) const {
    int displacement = 16;
    if (spawn.shape == 5) {
        for (const auto& other : otherSpawns) {
            if (other.definitionId > spawn.definitionId) {
                break;
            }
            if (other.level == spawn.level && other.position == spawn.position &&
                (other.shape == 0 || other.shape == 2)) {
                const auto definition = definitions_.find(other.definitionId);
                if (definition && definition->decorDisplacement != 16) {
                    displacement = definition->decorDisplacement;
                }
            }
        }
    }
    const auto& terrain = region.plane(spawn.level).terrain();
    const auto& tile = terrain.tile({spawn.position.x, spawn.position.y});
    return LocationLoader{}.load(spawn, definitions_.find(spawn.definitionId), region.origin(),
                                 tile.scenePlane, terrain, displacement);
}

}
