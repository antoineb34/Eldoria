#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "metadata/RegionIndex.h"
#include "region/Region.h"
#include "render/scene/RenderScene.h"
#include "world/region/Region.h"

namespace eld::elforge {

inline constexpr int MapCenterTiles = eld::world::Terrain::Size / 2;

struct MapViewCameraVariant {
  std::size_t scenePlane;
  std::size_t locationOrdinal;
  eld::world::QuarterTurn rotation;
  eld::math::Vec3 anchor;
  std::size_t insetObject;
  std::size_t outsetObject;
};

struct MapViewStats {
  std::size_t neighborhoodRegions = 0;
  std::size_t locPlacements = 0;
  std::size_t locModelInstances = 0;
  std::size_t locModelParts = 0;
  std::size_t locModelVariants = 0;
  std::size_t terrainTriangles = 0;
  std::size_t terrainDrawBuckets = 0;
  std::size_t locTriangles = 0;
  std::size_t locDrawBuckets = 0;
  std::size_t cameraDependentParts = 0;
  double buildMilliseconds = 0.0;
};

struct MapPickRange {
    std::size_t object;
    std::size_t ordinal;
    std::size_t mesh;
    std::size_t firstIndex;
    std::size_t indexCount;
};

struct MapViewState {
  std::vector<MapPickRange> pickRanges;
  eld::math::Vec3 cameraOffset{};
  eld::assets::metadata::RegionIndexEntry indexEntry;
  eld::assets::region::Region centerTerrain; // Native inspection and dumps.
  eld::world::Region region;

  int worldBaseX() const { return region.origin().x; }
  int worldBaseY() const { return region.origin().y; }

  eld::math::Vec3 locationPoint(const eld::world::Location &location) const;
  eld::math::Vec3 tilePoint(std::size_t plane, eld::world::Position position) const;

  std::array<float, eld::world::Region::PlaneCount> averagePlaneHeights{};
  eld::render::RenderScene scene;
  std::array<std::size_t, eld::world::Region::PlaneCount> terrainObjectIndices{};
  // A displayed plane may include meshes from several native bridge layers.
  std::array<std::vector<int>, eld::world::Region::PlaneCount> terrainSourcePlanes;
  std::array<std::vector<std::size_t>, eld::world::Region::PlaneCount> locObjectIndices;
  std::vector<MapViewCameraVariant> cameraVariants;
  std::vector<std::uint16_t> missingNeighborRegionIds;
  MapViewStats stats;
};

void resetMapView(std::size_t &plane, float &yaw, float &pitch, float &distance);

void updateMapViewScene(MapViewState &viewState, std::size_t plane,
                        bool showTerrain, bool showLocs, float yaw, float pitch,
                        float distance, std::uint32_t viewportWidth,
                        std::uint32_t viewportHeight);

eld::render::RenderObject toPreviewObject(eld::render::RenderObject object);

std::optional<eld::world::TerrainLayerPosition> pickMapTerrain(
    const MapViewState& state, std::size_t plane, float viewportX, float viewportY);

std::optional<std::size_t> pickMapLocation(const MapViewState &viewState, std::size_t plane,
                                           float viewportX, float viewportY);

} // namespace eld::elforge
