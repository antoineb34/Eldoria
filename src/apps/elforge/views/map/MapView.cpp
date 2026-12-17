#include "views/map/MapView.h"

#include <chrono>
#include <cstdint>
#include <utility>

#include "world/World.h"

namespace eld::elforge {

namespace {

float averagePlaneHeight(const eld::world::Terrain &terrain) {
  double sum = 0;
  for (const auto &tile : terrain.tiles()) {
    sum += terrain.corner(tile.position).height;
  }
  // The preview's camera target is quantized to one native height unit.
  return static_cast<int>(sum * 128.0 / terrain.tiles().size()) / 128.0f;
}

eld::render::RenderObject toPreviewObject(eld::render::RenderObject object) {
  // The model preview projects positive Z north. The region builder emits
  // positive Z south, with its location rotations around the vertical axis.
  object.transform.position.z = -object.transform.position.z;
  object.transform.rotation.y = -object.transform.rotation.y;
  object.transform.scale.z = -object.transform.scale.z;
  return object;
}

} // namespace

MapView::MapView(const eld::assets::region::RegionStore &regions,
                 const eld::floor::FloorStore &floors,
                 const eld::location::LocationStore &locations,
                 const eld::assets::model::ModelStore &models,
                 eld::graphics::ModelLibrary &modelLibrary,
                 eld::graphics::TextureLibrary &textureLibrary)
    : regions_(regions), regionLoader_(regions, locations),
      regionBuilder_(floors, models, textureLibrary, modelLibrary) {}

MapViewState MapView::build(const eld::assets::metadata::RegionIndexEntry &indexEntry) const {
  const auto data = regions_.read(indexEntry.regionId);
  return build(indexEntry, *data, regionLoader_.load(*data));
}

MapViewState MapView::build(const eld::assets::metadata::RegionIndexEntry &indexEntry,
                            const eld::assets::region::Region& source, eld::world::Region region) const {
  using Clock = std::chrono::steady_clock;
  const auto started = Clock::now();
  MapViewState view{.indexEntry = indexEntry, .centerTerrain = source, .region = std::move(region)};
  const auto origin = view.region.origin();
  const eld::world::TerrainOrigin center{origin.x + MapCenterTiles, origin.y + MapCenterTiles};
  view.scene.camera.verticalFov = 0.96f;
  view.scene.camera.nearPlane = 0.5f;
  view.scene.camera.farPlane = 512.0f;

  for (int dx = -1; dx <= 1; ++dx) {
    for (int dy = -1; dy <= 1; ++dy) {
      const auto id = eld::world::World::regionId({indexEntry.regionX() + dx, indexEntry.regionY() + dy});
      if (id && regions_.contains(*id)) {
        ++view.stats.neighborhoodRegions;
      } else if (id) {
        view.missingNeighborRegionIds.push_back(*id);
      }
    }
  }

  const auto appendObject = [&](eld::render::RenderObject object) {
    object.visible = false;
    const auto index = view.scene.objects.size();
    view.scene.objects.push_back(toPreviewObject(std::move(object)));
    return index;
  };

  for (std::size_t plane = 0; plane < eld::world::Region::PlaneCount; ++plane) {
    auto build = regionBuilder_.build(view.region, center, {
        .plane = plane, .sceneryBatch = {.scope = eld::graphics::LocationBatchScope::Region, .combineBlended = true},
    });
    view.terrainObjectIndices[plane] = appendObject(std::move(build.terrain->object));
    view.averagePlaneHeights[plane] = averagePlaneHeight(view.region.plane(plane).terrain());
    for (std::size_t i = 0;
         i < build.scenery.objects.size(); ++i) {
      const auto index = appendObject(
          std::move(build.scenery.objects[i]));

      view.locObjectIndices[plane].push_back(index);

      const auto& placement = build.scenery.placements.at(i);
      const auto& model = view.scene.objects[index].model;

      if (!model) continue;

      if (placement.direct) {
        for (std::size_t m = 0; m < model->meshes.size(); ++m) {
          view.pickRanges.push_back({
              index, *placement.direct, m, 0,
              model->meshes[m].indices.size()
          });
        }
      } else {
        for (const auto& range : placement.ranges) {
          view.pickRanges.push_back({
              index, range.locationIndex, 0,
              range.firstIndex, range.indexCount
          });
        }
      }
    }
    for (auto &decoration : build.scenery.decorations) {
      const auto inset = appendObject(std::move(decoration.inset));
      const auto outset = appendObject(std::move(decoration.outset));
      for (const auto index : {inset, outset}) {
        const auto& model = view.scene.objects[index].model;
        if (!model) continue;

        for (std::size_t m = 0; m < model->meshes.size(); ++m) {
          view.pickRanges.push_back({
              index, decoration.locationIndex, m, 0,
              model->meshes[m].indices.size()
          });
        }
      }

      auto anchor = decoration.anchor;
      anchor.z = -anchor.z;
      view.cameraVariants.push_back({plane, decoration.locationIndex, decoration.rotation, anchor, inset, outset});
    }

    view.stats.locPlacements += build.stats.placements;
    view.stats.locModelInstances += build.stats.locationInstances;
    view.stats.locModelParts += build.stats.locationParts;
    view.stats.locModelVariants += build.stats.locationVariants;
    view.stats.terrainTriangles += build.stats.terrainTriangles;
    view.stats.terrainDrawBuckets += build.stats.terrainDrawSections;
    view.stats.locTriangles += build.stats.locationTriangles;
    view.stats.locDrawBuckets += build.stats.locationDrawSections;
    view.stats.cameraDependentParts += build.scenery.decorations.size();
  }

  view.stats.buildMilliseconds = std::chrono::duration<double, std::milli>(Clock::now() - started).count();
  updateMapViewScene(view, 0, true, true, 0.75f, 0.62f, 82.0f, 1, 1);
  return view;
}

} // namespace eld::elforge
