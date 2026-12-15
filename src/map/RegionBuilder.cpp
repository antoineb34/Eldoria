#include "RegionBuilder.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <optional>
#include <utility>
#include <vector>

#include "map/MapTile.h"
#include "world/World.h"

namespace eld::runtime::map {

namespace {

constexpr float CacheHeightScale =
    -1.0f / 128.0f;

constexpr std::array<int, 4> WallDecorationForwardX{
    1, 0, -1, 0
};

constexpr std::array<int, 4> WallDecorationForwardZ{
    0, -1, 0, 1
};


eld::world::TerrainOrigin regionOrigin(
    std::uint16_t regionId
) {
    return {
        static_cast<int>(regionId >> 8) *
            static_cast<int>(eld::map::RegionSize),

        static_cast<int>(regionId & 0xFFu) *
            static_cast<int>(eld::map::RegionSize)
    };
}


std::optional<eld::world::FloorId> floorId(
    std::uint8_t rawId
) {
    if (rawId == 0) {
        return std::nullopt;
    }

    return static_cast<eld::world::FloorId>(
        rawId - 1
    );
}


eld::world::QuarterTurn rotation(
    std::uint8_t value
) {
    return static_cast<eld::world::QuarterTurn>(
        value & 3u
    );
}


std::uint8_t scenePlane(
    std::size_t sourcePlane,
    std::uint8_t levelOneSettings
) {
    const bool bridge =
        eld::map::hasTileFlag(
            levelOneSettings,
            eld::map::TileFlag::Bridge
        );

    if (bridge && sourcePlane > 0) {
        return static_cast<std::uint8_t>(
            sourcePlane - 1
        );
    }

    return static_cast<std::uint8_t>(
        sourcePlane
    );
}


std::size_t tileIndex(
    std::size_t plane,
    std::size_t x,
    std::size_t y
) {
    constexpr std::size_t Size =
        eld::map::RegionSize;

    return
        plane * Size * Size +
        x * Size +
        y;
}


std::size_t heightIndex(
    std::size_t plane,
    std::size_t x,
    std::size_t y
) {
    constexpr std::size_t Size =
        eld::map::RegionSize + 1;

    return
        plane * Size * Size +
        x * Size +
        y;
}


// Get a height sample.
//
// x/y may equal RegionSize because Terrain stores
// a 65x65 corner grid for a 64x64 tile grid.
//
// When that happens we use the neighboring region.
// If it is unavailable, clamp to our own edge.
int mapHeight(
    const eld::map::MapLoader& maps,
    const TerrainSource& terrainAt,
    const eld::map::TerrainData& center,
    std::uint16_t regionId,
    std::size_t plane,
    std::size_t x,
    std::size_t y
) {
    constexpr std::size_t Size =
        eld::map::RegionSize;

    const int baseRegionX =
        static_cast<int>(regionId >> 8);

    const int baseRegionY =
        static_cast<int>(regionId & 0xFFu);

    const int targetRegionX =
        baseRegionX +
        static_cast<int>(x / Size);

    const int targetRegionY =
        baseRegionY +
        static_cast<int>(y / Size);

    const std::size_t localX =
        x % Size;

    const std::size_t localY =
        y % Size;


    if (
        targetRegionX >= 0 &&
        targetRegionX <= 255 &&
        targetRegionY >= 0 &&
        targetRegionY <= 255
    ) {
        const auto targetRegionId =
            static_cast<std::uint16_t>(
                (targetRegionX << 8) |
                targetRegionY
            );

        if (maps.contains(targetRegionId)) {
            return terrainAt(targetRegionId)
                .tile(
                    plane,
                    localX,
                    localY
                )
                .height;
        }
    }


    return center
        .tile(
            plane,
            std::min(x, Size - 1),
            std::min(y, Size - 1)
        )
        .height;
}


eld::world::Terrain buildTerrain(
    std::uint16_t regionId,
    const eld::map::MapLoader& maps,
    const TerrainSource& terrainAt
) {
    constexpr std::size_t Size =
        eld::map::RegionSize;

    constexpr std::size_t Planes =
        eld::map::PlaneCount;

    constexpr std::size_t HeightSize =
        Size + 1;


    const auto origin =
        regionOrigin(regionId);

    const auto& source =
        terrainAt(regionId);


    // --------------------------------------------------------
    // Shared corner heights
    // --------------------------------------------------------

    std::vector<float> heights(
        Planes *
        HeightSize *
        HeightSize
    );


    for (
        std::size_t plane = 0;
        plane < Planes;
        ++plane
    ) {
        for (
            std::size_t x = 0;
            x <= Size;
            ++x
        ) {
            for (
                std::size_t y = 0;
                y <= Size;
                ++y
            ) {
                heights[
                    heightIndex(
                        plane,
                        x,
                        y
                    )
                ] =
                    static_cast<float>(
                        mapHeight(
                            maps,
                            terrainAt,
                            source,
                            regionId,
                            plane,
                            x,
                            y
                        )
                    ) *
                    CacheHeightScale;
            }
        }
    }


    // --------------------------------------------------------
    // Tiles
    // --------------------------------------------------------

    std::vector<eld::world::Tile> tiles(
        Planes *
        Size *
        Size
    );


    for (
        std::size_t sourcePlane = 0;
        sourcePlane < Planes;
        ++sourcePlane
    ) {
        for (
            std::size_t x = 0;
            x < Size;
            ++x
        ) {
            for (
                std::size_t y = 0;
                y < Size;
                ++y
            ) {
                const auto& sourceTile =
                    source.tile(
                        sourcePlane,
                        x,
                        y
                    );

                const auto levelOneSettings =
                    source.tile(
                        1,
                        x,
                        y
                    ).settings;


                eld::world::Tile tile{};

                tile.surface.underlay =
                    floorId(
                        sourceTile.underlayId
                    );

                tile.surface.overlay =
                    floorId(
                        sourceTile.overlayId
                    );


                if (tile.surface.overlay) {
                    tile.surface.shape =
                        static_cast<std::uint8_t>(
                            sourceTile.overlayShape +
                            1u
                        );

                    tile.surface.rotation =
                        rotation(
                            sourceTile.overlayRotation
                        );
                }


                tile.flags.solid =
                    sourceTile.hasFlag(
                        eld::map::TileFlag::Solid
                    );

                tile.flags.bridge =
                    sourceTile.hasFlag(
                        eld::map::TileFlag::Bridge
                    );

                tile.flags.roof =
                    sourceTile.hasFlag(
                        eld::map::TileFlag::Roof
                    );


                tile.sourcePlane =
                    static_cast<std::uint8_t>(
                        sourcePlane
                    );

                tile.scenePlane =
                    scenePlane(
                        sourcePlane,
                        levelOneSettings
                    );


                tiles[
                    tileIndex(
                        sourcePlane,
                        x,
                        y
                    )
                ] =
                    tile;
            }
        }
    }


    return eld::world::Terrain(
        origin,
        Size,
        Size,
        Planes,
        std::move(heights),
        std::move(tiles)
    );
}


using eld::map::MapLocationSpawn;
using eld::world::Location;
using eld::world::World;

Location resolveClipping(std::uint16_t regionId, const MapLocationSpawn& spawn,
                         const eld::map::TerrainData& sourceTerrain,
                         const std::optional<eld::location::LocationData>& definition)
{
    const auto origin = regionOrigin(regionId);
    Location location{};
    location.id = spawn.id;
    location.shape = spawn.type;
    location.rotation = rotation(spawn.rotation);
    location.tile = {origin.x + spawn.x, origin.y + spawn.y,
                     scenePlane(spawn.plane, sourceTerrain.tile(1, spawn.x, spawn.y).settings)};
    if (definition) {
        location.solid = definition->solid && !definition->hollow;
        location.interactable = std::ranges::any_of(definition->actions, [](const auto& action) {
            return !action.empty();
        });
    }
    const auto [width, length] = locationFootprint(spawn, definition);
    location.footprintWidth = width;
    location.footprintLength = length;
    return location;
}

Location resolveLocation(std::uint16_t regionId, const MapLocationSpawn& spawn,
                         const eld::map::TerrainData& sourceTerrain,
                         const std::optional<eld::location::LocationData>& definition,
                         const eld::world::Terrain& terrain, int displacement)
{
    auto location = resolveClipping(regionId, spawn, sourceTerrain, definition);
    const auto ground = terrain.cornerHeights(terrain.layerPosition(spawn.plane, spawn.x, spawn.y));
    location.position = {location.tile.x + location.footprintWidth * 0.5f, ground.average(),
                         location.tile.y + location.footprintLength * 0.5f};
    if (spawn.type == 5) {
        location.position.x += WallDecorationForwardX[spawn.rotation] * displacement / 128.0f;
        location.position.z += WallDecorationForwardZ[spawn.rotation] * displacement / 128.0f;
    }
    location.groundHeights = {ground.southwest, ground.southeast, ground.northeast, ground.northwest};
    return location;
}

} // namespace

std::pair<int, int> locationFootprint(const eld::map::MapLocationSpawn& spawn,
                                      const std::optional<eld::location::LocationData>& definition)
{
    if (!definition || (spawn.type != 10 && spawn.type != 11)) {
        return {1, 1};
    }
    if (spawn.rotation % 2 != 0) {
        return {definition->length, definition->width};
    }
    return {definition->width, definition->length};
}

eld::world::Location RegionBuilder::preview(
    std::uint16_t regionId, const MapLocationSpawn& spawn, const eld::map::MapLocationData& otherSpawns,
    const eld::map::MapLoader& maps, const eld::location::LocationLoader& definitions,
    const eld::world::Terrain& terrain
) const {
    int displacement = 16;
    if (spawn.type == 5) {
        for (const auto& other : otherSpawns) {
            if (other.id > spawn.id) {
                break;
            }
            if (other.plane == spawn.plane && other.x == spawn.x && other.y == spawn.y &&
                (other.type == 0 || other.type == 2)) {
                const auto definition = definitions.find(other.id);
                if (definition && definition->decorDisplacement != 16) {
                    displacement = definition->decorDisplacement;
                }
            }
        }
    }
    return resolveLocation(regionId, spawn, maps.terrain(regionId), definitions.find(spawn.id),
                           terrain, displacement);
}

eld::world::Region RegionBuilder::build(
    std::uint16_t regionId, const eld::map::MapLoader& maps,
    const eld::location::LocationLoader& definitions, const SpawnSource& source,
    const eld::world::Terrain* existingTerrain, const TerrainSource& terrainSource
) const {
    const auto spawnsAt = [&](std::uint16_t id) -> const eld::map::MapLocationData& {
        return source ? source(id) : maps.locations(id);
    };
    const TerrainSource terrainAt = [&](std::uint16_t id) -> const eld::map::TerrainData& {
        return terrainSource ? terrainSource(id) : maps.terrain(id);
    };
    auto terrain = existingTerrain ? *existingTerrain : buildTerrain(regionId, maps, terrainAt);
    const auto& spawns = spawnsAt(regionId);
    const auto& sourceTerrain = terrainAt(regionId);
    constexpr auto size = eld::map::RegionSize;
    std::array<std::uint8_t, eld::map::PlaneCount * size * size> wallOffsets;
    wallOffsets.fill(16);
    std::vector<Location> locations;
    locations.reserve(spawns.size());
    for (const auto& spawn : spawns) {
        const auto definition = definitions.find(spawn.id);
        auto& offset = wallOffsets[tileIndex(spawn.plane, spawn.x, spawn.y)];
        locations.push_back(resolveLocation(regionId, spawn, sourceTerrain, definition, terrain, offset));
        if ((spawn.type == 0 || spawn.type == 2) && definition && definition->decorDisplacement != 16) {
            offset = definition->decorDisplacement;
        }
    }

    eld::world::Region region(regionId, std::move(terrain), std::move(locations));
    // The native definition has byte-sized dimensions. Square footprints extend east
    // and north, while a seam wall can contribute one tile in either direction.
    constexpr int maxFootprint = 255;
    constexpr int reach = (maxFootprint - 1 + World::RegionSize - 1) / World::RegionSize;
    const auto coord = World::regionCoordFromId(regionId);
    const auto origin = region.terrain.origin();
    for (int dx = -reach; dx <= 1; ++dx) {
        for (int dy = -reach; dy <= 1; ++dy) {
            const auto neighbor = World::regionId({coord.x + dx, coord.y + dy});
            if (!neighbor || *neighbor == regionId || !maps.contains(*neighbor)) {
                continue;
            }
            const auto anchorOrigin = regionOrigin(*neighbor);
            for (const auto& spawn : spawnsAt(*neighbor)) {
                const int x = anchorOrigin.x + spawn.x;
                const int y = anchorOrigin.y + spawn.y;
                const int reachWest = spawn.type <= 3 ? 1 : 0;
                const int reachEast = spawn.type == 10 || spawn.type == 11 ? maxFootprint - 1 : reachWest;
                if (x + reachEast < origin.x || x - reachWest >= origin.x + World::RegionSize ||
                    y + reachEast < origin.y || y - reachWest >= origin.y + World::RegionSize) {
                    continue;
                }
                const auto definition = definitions.find(spawn.id);
                if (definition && definition->solid && !definition->hollow) {
                    eld::world::CollisionBuilder::addLocation(region.collision,
                        resolveClipping(*neighbor, spawn, terrainAt(*neighbor), definition));
                }
            }
        }
    }
    return region;
}

} // namespace eld::runtime::map
