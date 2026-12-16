#include "world/location/LocationLoader.h"

#include <algorithm>
#include <array>

namespace eld::world {

std::pair<int, int> LocationLoader::footprint(
    const eld::assets::region::Region::Location& spawn,
    const std::shared_ptr<const eld::location::LocationDefinition>& definition) {
    if (!definition || (spawn.shape != 10 && spawn.shape != 11)) {
        return {1, 1};
    }
    if (spawn.rotation % 2 != 0) {
        return {definition->length, definition->width};
    }
    return {definition->width, definition->length};
}

Location LocationLoader::loadClipping(const eld::assets::region::Region::Location& spawn,
                                      const std::shared_ptr<const eld::location::LocationDefinition>& definition,
                                      TerrainOrigin origin, int scenePlane) const {
    Location location{};
    location.id = spawn.definitionId;
    location.definition = definition;
    location.shape = spawn.shape;
    location.rotation = static_cast<QuarterTurn>(spawn.rotation & 3u);
    location.sourcePlane = spawn.level;
    location.tile = {origin.x + spawn.position.x, origin.y + spawn.position.y, scenePlane};
    if (definition) {
        location.solid = definition->solid && !definition->hollow;
        location.interactable = std::ranges::any_of(definition->actions, [](const auto& action) {
            return !action.empty();
        });
    }
    const auto [width, length] = footprint(spawn, definition);
    location.footprintWidth = width;
    location.footprintLength = length;
    return location;
}

Location LocationLoader::load(const eld::assets::region::Region::Location& spawn,
                              const std::shared_ptr<const eld::location::LocationDefinition>& definition,
                              TerrainOrigin origin, int scenePlane, const Terrain& terrain, int displacement) const {
    auto location = loadClipping(spawn, definition, origin, scenePlane);
    const auto ground = terrain.cornerHeights({spawn.position.x, spawn.position.y});
    location.position = {location.tile.x + location.footprintWidth * 0.5f, ground.average(),
                         location.tile.y + location.footprintLength * 0.5f};
    if (spawn.shape == 5) {
        constexpr std::array forwardX{1, 0, -1, 0};
        constexpr std::array forwardZ{0, -1, 0, 1};
        const auto turn = quarterTurns(location.rotation);
        location.position.x += forwardX[turn] * displacement / 128.0f;
        location.position.z += forwardZ[turn] * displacement / 128.0f;
    }
    location.groundHeights = {ground.southwest, ground.southeast, ground.northeast, ground.northwest};
    return location;
}

}
