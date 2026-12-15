#include "SceneLocationBuilder.h"

#include <array>
#include <cstddef>
#include <optional>

#include "ClassicTileRules.h"

namespace eld::render::map {
namespace {

constexpr std::array<int, 4> RotationWallType{1, 2, 4, 8};

constexpr std::array<int, 4> RotationWallCornerType{16, 32, 64, 128};

constexpr std::array<int, 4> WallDecorationForwardX{1, 0, -1, 0};

constexpr std::array<int, 4> WallDecorationForwardZ{0, -1, 0, 1};

constexpr std::size_t WallOffsetPlaneStride =
    eld::region::RegionData::Size * eld::region::RegionData::Size;
constexpr std::size_t WallOffsetCount =
    eld::region::RegionData::LevelCount * WallOffsetPlaneStride;

std::size_t wallOffsetIndex(std::size_t plane, std::size_t x, std::size_t z) {
  return plane * WallOffsetPlaneStride + x * eld::region::RegionData::Size + z;
}

SceneLocationKind kindForShape(std::uint8_t shape) {
  if (shape <= 3) {
    return SceneLocationKind::Wall;
  }

  if (shape >= 4 && shape <= 8) {
    return SceneLocationKind::WallDecoration;
  }

  if (shape >= 12 && shape <= 21) {
    return SceneLocationKind::Roof;
  }

  if (shape == 22) {
    return SceneLocationKind::GroundDecoration;
  }

  return SceneLocationKind::Location;
}

} // namespace

std::vector<SceneLocationPlacement> SceneLocationBuilder::build(
    const std::vector<eld::region::RegionData::Location> &spawns,
    const eld::location::LocationLoader &locations,
    const SceneLocationTileSampler &sampleTile) const {
  std::vector<SceneLocationPlacement> result;
  result.reserve(spawns.size());

  // World3D starts wall-decoration displacement at 16. Straight and L walls
  // can replace it for later type-5 wall decorations on the same tile.
  std::array<std::uint8_t, WallOffsetCount> wallOffsets{};
  wallOffsets.fill(16);

  for (const eld::region::RegionData::Location &spawn : spawns) {
    if (spawn.level >= eld::region::RegionData::LevelCount ||
        spawn.position.x < 0 || spawn.position.x >= eld::region::RegionData::Size ||
        spawn.position.y < 0 || spawn.position.y >= eld::region::RegionData::Size ||
        spawn.shape > 22 || spawn.rotation > 3) {
      continue;
    }

    const auto definition = locations.find(spawn.definitionId);
    if (!definition.has_value()) {
      continue;
    }

    const int x = spawn.position.x;
    const int z = spawn.position.y;
    const std::size_t plane = spawn.level;

    const eld::region::RegionData::Tile *southwest = sampleTile(plane, x, z);
    const eld::region::RegionData::Tile *southeast = sampleTile(plane, x + 1, z);
    const eld::region::RegionData::Tile *northeast = sampleTile(plane, x + 1, z + 1);
    const eld::region::RegionData::Tile *northwest = sampleTile(plane, x, z + 1);

    if (southwest == nullptr || southeast == nullptr || northeast == nullptr ||
        northwest == nullptr) {
      continue;
    }

    const eld::region::RegionData::Tile *levelOne = sampleTile(1, x, z);
    const std::uint8_t levelOneSettings =
        levelOne == nullptr ? 0 : levelOne->flags;

    const std::optional<std::size_t> scenePlane =
        ClassicTileRules::scenePlaneForSourcePlane(spawn.level,
                                                   levelOneSettings);
    if (!scenePlane.has_value()) {
      continue;
    }

    SceneLocationPlacement placement;
    placement.id = spawn.definitionId;
    placement.shape = spawn.shape;
    placement.rotation = spawn.rotation;
    placement.modelType = normalizedModelType(spawn.shape);
    placement.sourcePlane = spawn.level;
    placement.scenePlane = static_cast<std::uint8_t>(*scenePlane);
    placement.bridgeAttachment =
        spawn.level == 0 && ClassicTileRules::isBridge(levelOneSettings);
    placement.tileX = x;
    placement.tileZ = z;
    placement.kind = kindForShape(spawn.shape);
    placement.cornerHeights = {southwest->height, southeast->height,
                               northeast->height, northwest->height};
    placement.sceneY = (southwest->height + southeast->height +
                        northeast->height + northwest->height) >>
                       2;

    const int rotation = static_cast<int>(spawn.rotation);
    placement.primaryModelRotation = spawn.rotation;
    placement.sceneYaw = 0;

    if (spawn.shape == 10 || spawn.shape == 11) {
      int width = definition->width;
      int length = definition->length;

      if (spawn.rotation == 1 || spawn.rotation == 3) {
        const int oldWidth = width;
        width = length;
        length = oldWidth;
      }

      placement.footprintWidth = width;
      placement.footprintLength = length;
      placement.sceneX = x * TileSize + width * (TileSize / 2);
      placement.sceneZ = z * TileSize + length * (TileSize / 2);

      if (spawn.shape == 11) {
        placement.sceneYaw = EighthTurn;
      }
    } else {
      // Walls, wall decorations, type 9, roofs 12..21 and ground decor
      // are all inserted into World3D on one scene tile.
      placement.footprintWidth = 1;
      placement.footprintLength = 1;
      placement.sceneX = x * TileSize + TileSize / 2;
      placement.sceneZ = z * TileSize + TileSize / 2;
    }

    if (spawn.shape <= 3) {
      if (spawn.shape == 0) {
        placement.wallTypeA = RotationWallType[spawn.rotation];
      } else if (spawn.shape == 1 || spawn.shape == 3) {
        placement.wallTypeA = RotationWallCornerType[spawn.rotation];
      } else {
        const std::uint8_t nextRotation =
            static_cast<std::uint8_t>((spawn.rotation + 1u) & 3u);
        placement.wallTypeA = RotationWallType[spawn.rotation];
        placement.wallTypeB = RotationWallType[nextRotation];
        placement.primaryModelRotation =
            static_cast<std::uint8_t>(spawn.rotation + 4u);
        placement.secondaryModelRotation = nextRotation;
        placement.hasSecondaryModel = true;
      }
    } else if (spawn.shape >= 4 && spawn.shape <= 8) {
      placement.primaryModelRotation = 0;

      if (spawn.shape == 4 || spawn.shape == 5) {
        placement.decorationType = RotationWallType[spawn.rotation];
        placement.decorationAngle = rotation * QuarterTurn;
      } else if (spawn.shape == 6) {
        placement.decorationType = 256;
        placement.decorationAngle = rotation;
      } else if (spawn.shape == 7) {
        placement.decorationType = 512;
        placement.decorationAngle = rotation;
      } else {
        placement.decorationType = 768;
        placement.decorationAngle = rotation;
      }

      if (spawn.shape == 5) {
        const std::uint8_t offset =
            wallOffsets[wallOffsetIndex(plane, spawn.position.x, spawn.position.y)];

        placement.decorationOffsetX =
            WallDecorationForwardX[spawn.rotation] * static_cast<int>(offset);
        placement.decorationOffsetZ =
            WallDecorationForwardZ[spawn.rotation] * static_cast<int>(offset);
        placement.sceneX += placement.decorationOffsetX;
        placement.sceneZ += placement.decorationOffsetZ;
      }
    }

    result.push_back(placement);

    // World::addLoc calls setWallDecorationOffset after straight and L
    // walls. Preserve object-stream order so a type-5 decoration sees the
    // same wall displacement the classic client would have seen.
    if ((spawn.shape == 0 || spawn.shape == 2) &&
        definition->decorDisplacement != 16) {
      wallOffsets[wallOffsetIndex(plane, spawn.position.x, spawn.position.y)] =
          definition->decorDisplacement;
    }
  }

  return result;
}

} // namespace eld::render::map
