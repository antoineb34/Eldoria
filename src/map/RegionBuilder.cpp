#include "RegionBuilder.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <optional>
#include <utility>
#include <vector>

#include "region/RegionData.h"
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
            static_cast<int>(eld::region::RegionData::Size),

        static_cast<int>(regionId & 0xFFu) *
            static_cast<int>(eld::region::RegionData::Size)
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
        eld::region::hasTileFlag(
            levelOneSettings,
            eld::region::TileFlag::Bridge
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
        eld::region::RegionData::Size;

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
        eld::region::RegionData::Size + 1;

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
    const eld::region::RegionStore& maps,
    const TerrainSource& terrainAt,
    const eld::region::RegionData& center,
    std::uint16_t regionId,
    std::size_t plane,
    std::size_t x,
    std::size_t y
) {
    constexpr std::size_t Size =
        eld::region::RegionData::Size;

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
            return terrainAt(targetRegionId).tile(plane, {static_cast<int>(localX), static_cast<int>(localY)})
                .height;
        }
    }


    return center.tile(plane, {static_cast<int>(std::min(x, Size - 1)), static_cast<int>(std::min(y, Size - 1))})
        .height;
}


eld::world::Terrain buildTerrain(
    std::uint16_t regionId,
    const eld::region::RegionStore& maps,
    const TerrainSource& terrainAt
) {
    constexpr std::size_t Size =
        eld::region::RegionData::Size;

    constexpr std::size_t Planes =
        eld::region::RegionData::LevelCount;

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
                    source.tile(sourcePlane, {static_cast<int>(x), static_cast<int>(y)});

                const auto levelOneSettings =
                    source.tile(1, {static_cast<int>(x), static_cast<int>(y)}).flags;


                eld::world::Tile tile{};

                tile.surface.underlay =
                    floorId(
                        sourceTile.underlay
                    );

                tile.surface.overlay =
                    floorId(
                        sourceTile.overlay
                    );


                if (tile.surface.overlay) {
                    tile.surface.shape =
                        static_cast<std::uint8_t>(
                            sourceTile.shape +
                            1u
                        );

                    tile.surface.rotation =
                        rotation(
                            sourceTile.rotation
                        );
                }


                tile.flags.solid =
                    sourceTile.hasFlag(
                        eld::region::TileFlag::Solid
                    );

                tile.flags.bridge =
                    sourceTile.hasFlag(
                        eld::region::TileFlag::Bridge
                    );

                tile.flags.roof =
                    sourceTile.hasFlag(
                        eld::region::TileFlag::Roof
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



using eld::world::Location;
using eld::world::World;

Location resolveClipping(std::uint16_t regionId, const eld::region::RegionData::Location& spawn,
                         const eld::region::RegionData& sourceTerrain,
                         const std::optional<eld::location::LocationData>& definition)
{
    const auto origin = regionOrigin(regionId);
    Location location{};
    location.id = spawn.definitionId;
    location.shape = spawn.shape;
    location.rotation = rotation(spawn.rotation);
    location.tile = {origin.x + spawn.position.x, origin.y + spawn.position.y,
                     scenePlane(spawn.level, sourceTerrain.tile(1, spawn.position).flags)};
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

Location resolveLocation(std::uint16_t regionId, const eld::region::RegionData::Location& spawn,
                         const eld::region::RegionData& sourceTerrain,
                         const std::optional<eld::location::LocationData>& definition,
                         const eld::world::Terrain& terrain, int displacement)
{
    auto location = resolveClipping(regionId, spawn, sourceTerrain, definition);
    const auto ground = terrain.cornerHeights(terrain.layerPosition(spawn.level, spawn.position.x, spawn.position.y));
    location.position = {location.tile.x + location.footprintWidth * 0.5f, ground.average(),
                         location.tile.y + location.footprintLength * 0.5f};
    if (spawn.shape == 5) {
        location.position.x += WallDecorationForwardX[spawn.rotation] * displacement / 128.0f;
        location.position.z += WallDecorationForwardZ[spawn.rotation] * displacement / 128.0f;
    }
    location.groundHeights = {ground.southwest, ground.southeast, ground.northeast, ground.northwest};
    return location;
}

} // namespace

std::pair<int, int> locationFootprint(const eld::region::RegionData::Location& spawn,
                                      const std::optional<eld::location::LocationData>& definition)
{
    if (!definition || (spawn.shape != 10 && spawn.shape != 11)) {
        return {1, 1};
    }
    if (spawn.rotation % 2 != 0) {
        return {definition->length, definition->width};
    }
    return {definition->width, definition->length};
}

eld::world::Location RegionBuilder::preview(
    std::uint16_t regionId, const eld::region::RegionData::Location& spawn, const std::vector<eld::region::RegionData::Location>& otherSpawns,
    const eld::region::RegionStore& maps, const eld::location::LocationLoader& definitions,
    const eld::world::Terrain& terrain
) const {
    int displacement = 16;
    if (spawn.shape == 5) {
        for (const auto& other : otherSpawns) {
            if (other.definitionId > spawn.definitionId) {
                break;
            }
            if (other.level == spawn.level && other.position == spawn.position &&
                (other.shape == 0 || other.shape == 2)) {
                const auto definition = definitions.find(other.definitionId);
                if (definition && definition->decorDisplacement != 16) {
                    displacement = definition->decorDisplacement;
                }
            }
        }
    }
    return resolveLocation(regionId, spawn, maps.read(regionId), definitions.find(spawn.definitionId),
                           terrain, displacement);
}

eld::world::Region RegionBuilder::build(
    std::uint16_t regionId, const eld::region::RegionStore& maps,
    const eld::location::LocationLoader& definitions, const SpawnSource& source,
    const eld::world::Terrain* existingTerrain, const TerrainSource& terrainSource
) const {
    const auto spawnsAt = [&](std::uint16_t id) -> const std::vector<eld::region::RegionData::Location>& {
        return source ? source(id) : maps.read(id).locations;
    };
    const TerrainSource terrainAt = [&](std::uint16_t id) -> const eld::region::RegionData& {
        return terrainSource ? terrainSource(id) : maps.read(id);
    };
    auto terrain = existingTerrain ? *existingTerrain : buildTerrain(regionId, maps, terrainAt);
    const auto& spawns = spawnsAt(regionId);
    const auto& sourceTerrain = terrainAt(regionId);
    constexpr auto size = eld::region::RegionData::Size;
    std::array<std::uint8_t, eld::region::RegionData::LevelCount * size * size> wallOffsets;
    wallOffsets.fill(16);
    std::vector<Location> locations;
    locations.reserve(spawns.size());
    for (const auto& spawn : spawns) {
        const auto definition = definitions.find(spawn.definitionId);
        auto& offset = wallOffsets[tileIndex(spawn.level, spawn.position.x, spawn.position.y)];
        locations.push_back(resolveLocation(regionId, spawn, sourceTerrain, definition, terrain, offset));
        if ((spawn.shape == 0 || spawn.shape == 2) && definition && definition->decorDisplacement != 16) {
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
                const int x = anchorOrigin.x + spawn.position.x;
                const int y = anchorOrigin.y + spawn.position.y;
                const int reachWest = spawn.shape <= 3 ? 1 : 0;
                const int reachEast = spawn.shape == 10 || spawn.shape == 11 ? maxFootprint - 1 : reachWest;
                if (x + reachEast < origin.x || x - reachWest >= origin.x + World::RegionSize ||
                    y + reachEast < origin.y || y - reachWest >= origin.y + World::RegionSize) {
                    continue;
                }
                const auto definition = definitions.find(spawn.definitionId);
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
