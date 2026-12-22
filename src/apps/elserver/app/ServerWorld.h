#pragma once

#include <cstdint>
#include <optional>

#include "apps/content/ProjectContent.h"
#include "game/GameWorld.h"

namespace eld::elserver
{
    // Standalone and embedded servers use the same native loaders.
    world::World loadServerRegions(const std::filesystem::path& cache,
                                   const app::content::ProjectContent& project, bool logRegions);

    struct PlaytestWorld {
        world::TilePosition spawn;
        game::GameWorld simulation;
    };

    PlaytestWorld loadPlaytestWorld(const std::filesystem::path& cache, const app::content::ProjectContent& project,
                                    world::TilePosition spawn, std::optional<std::uint32_t> nearNpc = std::nullopt);

    // Resolve a gameplay definition, never a native appearance ID or a live instance ID.
    world::TilePosition playtestSpawnNearNpc(const world::World& regions, const game::GameplayContent& content,
                                            std::uint32_t definition);

    // Assemble the single-player simulation from already decoded data.
    game::GameWorld makePlaytestWorld(world::World regions, game::GameplayContent content,
                                      const app::content::ProjectContent& project, world::TilePosition spawn);
}
