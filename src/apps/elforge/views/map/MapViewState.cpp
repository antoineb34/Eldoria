#include "views/map/MapViewState.h"

#include <algorithm>
#include <cmath>
#include <numbers>

#include "render/camera/Projection.h"
#include "render/picking/ScenePicker.h"
#include "render/picking/SceneRay.h"

namespace eld::elforge {

namespace {

bool diagonalDecorationUsesInset(const MapViewCameraVariant &variant, const eld::math::Vec3 &camera) {
    const auto relative = variant.anchor - camera;
    const auto rotation = eld::world::quarterTurns(variant.rotation);
    const float nearestX = rotation == 1 || rotation == 2 ? -relative.x : relative.x;
    const float nearestZ = rotation == 2 || rotation == 3 ? -relative.z : relative.z;
    return nearestZ <= nearestX;
}

}

eld::math::Vec3 MapViewState::locationPoint(const eld::world::Location &location) const {
    return {location.position.x - (worldBaseX() + MapCenterTiles), location.position.y,
            location.position.z - (worldBaseY() + MapCenterTiles)};
}

eld::math::Vec3 MapViewState::tilePoint(std::size_t plane, eld::world::Position position) const {
    const float height = region.plane(plane).terrain().cornerHeights(position).average();
    return {position.x + 0.5f - MapCenterTiles, height, position.y + 0.5f - MapCenterTiles};
}

void resetMapView(std::size_t &plane, float &yaw, float &pitch, float &distance) {
    plane = 0;
    yaw = 0.75f;
    pitch = 0.62f;
    distance = 82.0f;
}

void updateMapViewScene(MapViewState &viewState, std::size_t plane, bool showTerrain, bool showLocs,
                        float yaw, float pitch, float distance, std::uint32_t viewportWidth,
                        std::uint32_t viewportHeight) {
    plane = std::min(plane, eld::world::Region::PlaneCount - 1);
    auto &camera = viewState.scene.camera;
    camera.viewportWidth = std::max(viewportWidth, 1u);
    camera.viewportHeight = std::max(viewportHeight, 1u);

    const float horizontalDistance = std::cos(pitch) * distance;
    camera.position = {
        std::sin(yaw) * horizontalDistance,
        viewState.averagePlaneHeights[plane] + std::sin(pitch) * distance,
        std::cos(yaw) * horizontalDistance,
    };
    camera.position = camera.position + viewState.cameraOffset;
    camera.rotation = {pitch, yaw + std::numbers::pi_v<float>, 0.0f};

    auto &objects = viewState.scene.objects;
    for (std::size_t current = 0; current < eld::world::Region::PlaneCount; ++current) {
        auto &terrain = objects[viewState.terrainObjectIndices[current]];
        terrain.visible = terrain.model && showTerrain && current == plane;
        for (const auto index : viewState.locObjectIndices[current]) {
            objects[index].visible = showLocs && current == plane;
        }
    }

    for (const auto &variant : viewState.cameraVariants) {
        const bool onPlane = showLocs && variant.scenePlane == plane;
        const bool inset = diagonalDecorationUsesInset(variant, camera.position);
        objects[variant.insetObject].visible = onPlane && inset;
        objects[variant.outsetObject].visible = onPlane && !inset;
    }
}

eld::render::RenderObject toPreviewObject(eld::render::RenderObject object) {
  // The model preview projects positive Z north. The region builder emits
  // positive Z south, with its location rotations around the vertical axis.
  object.transform.position.z = -object.transform.position.z;
  object.transform.rotation.y = -object.transform.rotation.y;
  object.transform.scale.z = -object.transform.scale.z;
  return object;
}

std::optional<world::TerrainLayerPosition> pickMapTerrain(
    const MapViewState& state, std::size_t plane, float x, float y) {
    if (plane >= world::Region::PlaneCount) return std::nullopt;
    const auto& camera = state.scene.camera;
    const auto ray = render::makePreviewSceneRay(camera, x, y);
    if (!ray) return std::nullopt;

    // Brush tools ignore scenery. Intersect the same projected mesh as the
    // viewport, including the source level of the visible bridge deck.
    render::RenderScene terrain;
    terrain.camera = camera;
    const auto index = state.terrainObjectIndices[plane];
    if (index < state.scene.objects.size())
        terrain.objects.push_back(state.scene.objects[index]);
    const auto hit = render::ScenePicker{}.pick(
        terrain, x, y, render::PickingProjection::ModelPreview);
    if (hit && hit->meshIndex < state.terrainSourcePlanes[plane].size()) {
        const auto point = ray->origin + ray->direction * hit->depth;
        const int tx = int(std::floor(point.x + MapCenterTiles));
        const int ty = int(std::floor(point.z + MapCenterTiles));
        if (!world::Terrain::contains({tx, ty})) return std::nullopt;
        return world::TerrainLayerPosition{
            state.worldBaseX() + tx, state.worldBaseY() + ty,
            state.terrainSourcePlanes[plane][hit->meshIndex]};
    }

    // Empty native tiles have no mesh. Keep a blank region paintable by
    // intersecting its editable grid, without snapping clicks outside it.
    const auto& grid = state.region.plane(plane).terrain();
    float nearest = camera.farPlane;
    std::optional<world::TerrainLayerPosition> result;
    const auto corner = [&](world::Position p) {
        return math::Vec3{float(p.x - MapCenterTiles), grid.corner(p).height,
                          float(p.y - MapCenterTiles)};
    };
    for (const auto& tile : grid.tiles()) {
        if (tile.scenePlane != plane || tile.surface.underlay || tile.surface.overlay)
            continue;
        const auto sw = corner(tile.corners[0]), ne = corner(tile.corners[2]);
        for (const auto third : {tile.corners[1], tile.corners[3]}) {
            const auto face = render::intersectTriangle(*ray, sw, ne, corner(third));
            if (!face || face->depth < camera.nearPlane || face->depth >= nearest) continue;
            nearest = face->depth;
            result = world::TerrainLayerPosition{
                state.worldBaseX() + tile.position.x, state.worldBaseY() + tile.position.y,
                static_cast<int>(plane)};
        }
    }
    return result;
}

std::optional<std::size_t> pickMapLocation(
    const MapViewState& state,
    std::size_t plane,
    float x, float y) {

    if (plane >= eld::world::Region::PlaneCount)
        return std::nullopt;

    const auto hit =
        eld::render::ScenePicker{}.pick(
            state.scene, x, y,
            eld::render::PickingProjection::ModelPreview);

    if (!hit)
        return std::nullopt;

    for (const auto& range : state.pickRanges) {

        if (range.object != hit->objectIndex ||
            range.mesh != hit->meshIndex)
            continue;

        if (hit->firstIndex < range.firstIndex ||
            hit->firstIndex - range.firstIndex >=
                range.indexCount)
            continue;

        if (range.ordinal >=
                state.region.locations().size())
            continue;

        const auto& location =
            state.region.location(range.ordinal);

        if (location.tile.plane !=
                static_cast<int>(plane))
            continue;

        return range.ordinal;
    }

    // Terrain and other non-placement geometry may
    // occlude an object, but cannot select it.
    return std::nullopt;
}

} // namespace eld::elforge
