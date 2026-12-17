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


std::optional<std::size_t> pickMapLocation(
    const MapViewState& state, std::size_t plane,
    float x, float y) {

    const auto& camera = state.scene.camera;
    const auto view = eld::render::buildViewMatrix(camera);
    const auto projection =
        eld::render::buildProjectionMatrix(camera);

    float nearest = camera.farPlane;
    std::optional<std::size_t> selected;

    for (const auto& range : state.pickRanges) {
        const auto& object = state.scene.objects[range.object];

        if (!object.visible || !object.model)
            continue;

        if (range.ordinal >= state.region.locations().size())
            continue;

        const auto& location = state.region.location(range.ordinal);

        if (location.tile.plane != static_cast<int>(plane))
            continue;

        const auto& mesh = object.model->meshes.at(range.mesh);
        const auto transform =
            eld::render::buildModelMatrix(object.transform);

        const auto project = [&](std::uint32_t index) {
            return eld::render::projectPoint(
                transform.transformPoint(mesh.vertices[index].position),
                view, projection, camera);
        };

        const auto end = std::min(
            mesh.indices.size(),
            range.firstIndex + range.indexCount);

        for (auto i = range.firstIndex; i + 2 < end; i += 3) {
            const auto a = project(mesh.indices[i]);
            const auto b = project(mesh.indices[i + 1]);
            const auto c = project(mesh.indices[i + 2]);

            if (a.depth < camera.nearPlane ||
                b.depth < camera.nearPlane ||
                c.depth < camera.nearPlane)
                continue;

            const float determinant =
                (b.y - c.y) * (a.x - c.x) +
                (c.x - b.x) * (a.y - c.y);

            if (std::abs(determinant) < 0.00001f)
                continue;

            const float u =
                ((b.y - c.y) * (x - c.x) +
                 (c.x - b.x) * (y - c.y)) / determinant;

            const float v =
                ((c.y - a.y) * (x - c.x) +
                 (a.x - c.x) * (y - c.y)) / determinant;

            const float w = 1.0f - u - v;

            if (u < 0 || v < 0 || w < 0)
                continue;

            const float depth =
                1.0f / (u/a.depth + v/b.depth + w/c.depth);

            if (depth < nearest) {
                nearest = depth;
                selected = range.ordinal;
            }
        }
    }

    return selected;
}

} // namespace eld::elforge
