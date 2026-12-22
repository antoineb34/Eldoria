#include "app/ServerWorld.h"

#include "InteractionPackets.h"
#include "app/GameplayContentLoader.h"
#include "apps/content/NpcContent.h"
#include "assets/Assets.h"
#include "world/region/RegionLoader.h"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <iostream>
#include <set>
#include <stdexcept>
#include <string>
#include <tuple>
#include <utility>

namespace eld::elserver
{
    namespace
    {
        std::string describe(world::TilePosition tile)
        {
            return "(" + std::to_string(tile.x) + ", " + std::to_string(tile.y) +
                ", plane " + std::to_string(tile.plane) + ")";
        }

        std::string describe(const game::NpcSpawn& npc)
        {
            return "gameplay NPC " + std::to_string(static_cast<std::uint32_t>(npc.definition)) +
                " at " + describe(npc.home);
        }

        bool validTile(world::TilePosition tile)
        {
            return tile.x >= 0 && tile.x < 16384 && tile.y >= 0 && tile.y < 16384 &&
                   tile.plane >= 0 && tile.plane < 4;
        }
    }

    world::World loadServerRegions(const std::filesystem::path& cache,
                                   const app::content::ProjectContent& project, bool logRegions)
    {
        if (project.skilling.has_value() != protocol::hasSkillingContent(project.compatibilityId)) {
            throw std::invalid_argument("Content skilling features do not match its wire compatibility ID");
        }
        asset::Assets assets(cache);
        project.validateAssets(assets);
        const world::RegionLoader loader(assets.regions, assets.locations);
        world::World regions;
        std::set<std::uint16_t> loaded;
        const auto load = [&](std::uint16_t id) {
            if (!loaded.insert(id).second) return;
            regions.insertRegion(loader.load(*assets.regions.read(id)));
        };
        for (const auto id : project.regions) {
            try {
                load(id);
            } catch (const std::exception& error) {
                throw std::invalid_argument("Cannot load required region " + std::to_string(id) + ": " + error.what());
            }
        }
        for (const auto center : project.regionCenters) {
            for (const auto id : world::World::desiredRegionIds(world::World::regionCoordAt(center))) {
                try {
                    load(id);
                } catch (const std::exception& error) {
                    if (logRegions) {
                        std::cerr << "world | could not load optional region " << id << " | " << error.what() << '\n';
                    }
                }
            }
        }
        if (!regions.regionAt(project.initialTile)) throw std::invalid_argument("World start region is unavailable");
        return regions;
    }

    world::TilePosition playtestSpawnNearNpc(const world::World& regions, const game::GameplayContent& content,
                                            std::uint32_t definition)
    {
        std::set<std::tuple<int, int, int>> occupied;
        for (const auto& npc : content.npcSpawns)
            occupied.emplace(npc.home.x, npc.home.y, npc.home.plane);

        bool found = false;
        // Manifest order breaks ties between homes. Use the same four cardinal
        // approaches as GameWorld::planMeleeApproach, including cross-region walls.
        for (const auto& npc : content.npcSpawns) {
            if (npc.definition != game::NpcDefinitionId{definition}) continue;
            found = true;
            const auto [x, y, plane] = npc.home;
            if (!validTile(npc.home)) throw std::invalid_argument("Invalid home for " + describe(npc));
            const std::array<world::TilePosition, 4> edges{{
                {x, y + 1, plane}, {x + 1, y, plane}, {x, y - 1, plane}, {x - 1, y, plane}
            }};
            for (const auto tile : edges) {
                if (!validTile(tile) || occupied.contains({tile.x, tile.y, tile.plane})) continue;
                if (regions.canMove(npc.home, tile) && regions.canMove(tile, npc.home)) return tile;
            }
        }
        const auto label = "gameplay NPC " + std::to_string(definition);
        if (!found) {
            throw std::invalid_argument("No spawn for " + label +
                ". Check the profile, place the NPC, then commit its spawn or start with working=true.");
        }
        throw std::invalid_argument("No free reachable tile beside " + label +
            ". Check the four adjacent tiles and walls, or specify x, y and plane.");
    }

    PlaytestWorld loadPlaytestWorld(const std::filesystem::path& cache, const app::content::ProjectContent& project,
                                    world::TilePosition spawn, std::optional<std::uint32_t> nearNpc)
    {
        // Use the same immutable rules for region discovery and gameplay. The editor
        // can place NPCs and the player outside the shipped world's loading windows.
        const auto data = app::content::readJson(project.gameplay);
        app::content::version(data);
        auto pinned = project;
        const auto require = [&](world::TilePosition tile) {
            if (!validTile(tile)) throw std::invalid_argument("Invalid playtest tile " + describe(tile));
            pinned.regions.push_back(*world::World::regionId(world::World::regionCoordAt(tile)));
        };
        if (!nearNpc) {
            require(spawn);
            pinned.regionCenters.push_back(spawn);
        }
        require(project.initialTile);
        for (const auto& placement : project.placements) require(placement.tile);
        for (const auto& npc : app::content::array<game::NpcSpawn>(data, "npc_spawns", app::content::readNpcSpawn)) {
            require(npc.home);
            pinned.regionCenters.push_back(npc.home);
        }
        if (data.contains("player_death") && data.at("player_death").contains("respawn")) {
            const auto respawn = app::content::tile(data.at("player_death").at("respawn"));
            require(respawn);
            pinned.regionCenters.push_back(respawn);
        }
        auto regions = loadServerRegions(cache, pinned, false);
        auto content = loadGameplayContent(project, regions, data);
        if (nearNpc) spawn = playtestSpawnNearNpc(regions, content, *nearNpc);
        return {spawn, makePlaytestWorld(std::move(regions), std::move(content), project, spawn)};
    }

    game::GameWorld makePlaytestWorld(world::World regions, game::GameplayContent content,
                                      const app::content::ProjectContent& project, world::TilePosition spawn)
    {
        const auto walkable = [&](world::TilePosition tile) {
            const auto* region = validTile(tile) ? regions.regionAt(tile) : nullptr;
            return region && !region->collision.blocked(tile);
        };
        if (!walkable(spawn)) {
            throw std::invalid_argument("Play Here tile " + describe(spawn) + " is blocked or unloaded");
        }
        if (!content.npcSpawns.empty() && !project.melee) {
            throw std::invalid_argument("NPC spawns require a profile with melee presentation bindings");
        }
        for (const auto& npc : content.npcSpawns) {
            if (!walkable(npc.home)) throw std::invalid_argument("Blocked or unloaded home for " + describe(npc));
            if (npc.home == spawn) throw std::invalid_argument("Play Here tile is occupied by " + describe(npc));
        }

        // It is useful to start a test beside a combatant. Only the death
        // respawn must be outside all leashes, as required by GameWorld.
        const auto nearby = [&](world::TilePosition tile) -> const game::NpcSpawn* {
            for (const auto& npc : content.npcSpawns) {
                const auto* rule = content.findNpc(npc.definition);
                if (rule && tile.plane == npc.home.plane &&
                    std::max(std::abs(tile.x - npc.home.x), std::abs(tile.y - npc.home.y)) <= rule->leashRadius) {
                    return &npc;
                }
            }
            return nullptr;
        };
        auto& respawn = content.playerDeath.respawn;
        if (!respawn && nearby(spawn)) {
            for (const auto tile : project.playerSpawns) {
                if (walkable(tile) && !nearby(tile)) {
                    respawn = tile;
                    break;
                }
            }
        }
        const auto deathTile = respawn.value_or(spawn);
        if (!walkable(deathTile)) {
            throw std::invalid_argument("Player death respawn " + describe(deathTile) + " is blocked or unloaded");
        }
        if (const auto* npc = nearby(deathTile)) {
            throw std::invalid_argument("Player death respawn " + describe(deathTile) +
                " is within the leash of " + describe(*npc) + ". Move the NPC or choose a safer respawn.");
        }
        return game::GameWorld(std::move(regions), {spawn}, 1, std::move(content));
    }
}
