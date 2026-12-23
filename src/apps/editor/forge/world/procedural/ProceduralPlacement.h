#pragma once

#include "world/WorldSession.h"

namespace eld::forge {

PlacementEdit planScatter(const ScatterLocations& command, const WorldSession& session,
                          const world::World& world, const location::LocationStore& definitions,
                          std::span<const world::TilePosition> protectedTiles);
PlacementEdit planAssembly(const PlaceAssembly& command, const WorldSession& session,
                           const world::World& world, const location::LocationStore& definitions,
                           std::span<const world::TilePosition> protectedTiles);
PlacementEdit replaceLocations(std::span<const PlacementId> ids, std::uint16_t definition,
                               const WorldSession& session, const location::LocationStore& definitions);

}
