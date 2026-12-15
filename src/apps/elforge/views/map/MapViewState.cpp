#include "views/map/MapViewState.h"

#include <algorithm>
#include <cmath>
#include <numbers>

#include "render/camera/Projection.h"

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
    const float height = region.plane(plane).terrain().corner(position).height;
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

std::optional<std::size_t> pickMapLocation(const MapViewState &viewState, std::size_t plane,
                                           float viewportX, float viewportY) {
    const auto &camera = viewState.scene.camera;
    const auto view = eld::render::buildViewMatrix(camera);
    const auto projection = eld::render::buildProjectionMatrix(camera);
    constexpr float radius = 18.0f;
    float nearest = radius * radius;
    std::optional<std::size_t> selected;
    for (const auto &location : viewState.region.locations()) {
        if (!location.definition || location.tile.plane != static_cast<int>(plane)) {
            continue;
        }
        const auto point = eld::render::projectPoint(viewState.locationPoint(location), view, projection, camera);
        if (point.depth < camera.nearPlane || point.depth > camera.farPlane) {
            continue;
        }
        const float dx = viewportX - point.x;
        const float dy = viewportY - point.y;
        const float distance = dx * dx + dy * dy;
        if (distance < nearest) {
            nearest = distance;
            selected = location.ordinal;
        }
    }
    return selected;
}

} // namespace eld::elforge
