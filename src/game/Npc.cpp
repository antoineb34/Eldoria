#include "GameWorld.h"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <stdexcept>
#include <utility>

namespace eld::game
{
    namespace
    {
        constexpr std::array<std::pair<int, int>, 8> Neighbors{{
            {0, 1}, {1, 1}, {1, 0}, {1, -1}, {0, -1}, {-1, -1}, {-1, 0}, {-1, 1}
        }};
    }

    void GameWorld::spawnNpcs()
    {
        for (const auto& spawn : content_.npcSpawns) {
            if (!walkable(spawn.home) || !npcTileFree(spawn.home, {})) {
                throw std::invalid_argument("NPC home is blocked or already occupied at " +
                    std::to_string(spawn.home.x) + "," + std::to_string(spawn.home.y));
            }
            const auto id = static_cast<NpcId>(npcs_.size() + 1);
            const auto& definition = *content_.findNpc(spawn.definition);
            Npc npc;
            npc.ref = {id, 1};
            npc.definition = definition.id;
            npc.home = npc.position = spawn.home;
            npc.homeFacing = npc.facing = spawn.facing;
            npc.health = {definition.maxHealth, definition.maxHealth};
            npc.nextWanderTick = definition.wanderTicks;
            npcs_.emplace(id, std::move(npc));
        }
    }

    bool GameWorld::npcTileFree(const world::TilePosition& tile, NpcId except) const
    {
        return std::ranges::none_of(npcs_, [&](const auto& entry) {
            return entry.first != except && entry.second.phase == LifePhase::Alive &&
                entry.second.position == tile;
        });
    }

    void GameWorld::moveNpc(Npc& npc, const world::TilePosition& next)
    {
        npc.facing = world::facingForStep(next.x - npc.position.x, next.y - npc.position.y);
        npc.position = next;
    }

    void GameWorld::advanceNpcLifecycle()
    {
        for (auto& [id, npc] : npcs_) {
            if (npc.phase == LifePhase::Alive ||
                (npc.phase == LifePhase::Dying && npc.phaseUntilTick > tick_)) {
                continue;
            }
            const auto& definition = *content_.findNpc(npc.definition);
            if (npc.phase == LifePhase::Dying) {
                npc.phase = LifePhase::WaitingRespawn;
                npc.phaseUntilTick = std::uint64_t{tick_} + definition.respawnTicks;
                combatEvents_.push_back(LifeChanged{tick_, npc.ref, npc.phase, npc.position});
            }
            if (npc.pendingLoot &&
                placeGroundItem(npc.pendingLoot->stack, npc.position, npc.pendingLoot->owner)) {
                npc.pendingLoot.reset();
            }
            if (!npc.pendingLoot && npc.phaseUntilTick <= tick_ && npcTileFree(npc.home, id)) {
                ++npc.ref.generation;
                npc.phase = LifePhase::Alive;
                npc.phaseUntilTick = 0;
                npc.position = npc.home;
                npc.facing = npc.homeFacing;
                npc.health.current = npc.health.maximum;
                npc.nextWanderTick = std::uint64_t{tick_} + definition.wanderTicks;
                npc.nextAttackTick = 0;
                npc.retaliatingTo.reset();
                npc.returningHome = false;
                npc.contributions.clear();
                combatEvents_.push_back(LifeChanged{tick_, npc.ref, npc.phase, npc.position});
            }
        }
    }

    void GameWorld::advanceNpcMovement()
    {
        for (auto& [id, npc] : npcs_) {
            if (npc.phase != LifePhase::Alive || advanceNpcPursuit(npc) || npc.nextWanderTick > tick_) {
                continue;
            }
            const auto& definition = *content_.findNpc(npc.definition);
            if (definition.wanderRadius == 0 || definition.wanderTicks == 0) {
                continue;
            }
            npc.nextWanderTick = std::uint64_t{tick_} + definition.wanderTicks;
            std::array<world::TilePosition, Neighbors.size()> reachable{};
            std::uint32_t count = 0;
            for (const auto& [dx, dy] : Neighbors) {
                const world::TilePosition next{npc.position.x + dx, npc.position.y + dy, npc.position.plane};
                const auto fromHome = std::max(std::abs(next.x - npc.home.x), std::abs(next.y - npc.home.y));
                if (fromHome <= definition.wanderRadius && world_.canMove(npc.position, next) &&
                    npcTileFree(next, id)) {
                    reachable[count++] = next;
                }
            }
            if (count != 0) {
                moveNpc(npc, reachable[count == 1 ? 0 : roll(count)]);
            }
        }
    }

    bool GameWorld::advanceNpcPursuit(Npc& npc)
    {
        if (npc.retaliatingTo && !retaliationTarget(npc)) {
            const Interaction* earliest = nullptr;
            for (const auto& [id, player] : players_) {
                if (player.phase == LifePhase::Alive && player.interaction &&
                    player.interaction->target == InteractionTarget{npc.ref} &&
                    withinLeash(npc, player.position) &&
                    (!earliest || player.interaction->order < earliest->order)) {
                    earliest = &*player.interaction;
                    npc.retaliatingTo = PlayerRef{id, player.generation};
                }
            }
        }
        if (npc.retaliatingTo) {
            if (const auto* target = retaliationTarget(npc)) {
                if (inMeleeRange(npc.position, target->position)) {
                    return true;
                }
                if (auto approach = planMeleeApproach(npc, target->position, true)) {
                    moveNpc(npc, approach->route.front());
                    return true;
                }
            }
            npc.retaliatingTo.reset();
            npc.returningHome = true;
        }
        if (!npc.returningHome) {
            return false;
        }
        if (npc.position != npc.home) {
            if (const auto path = findApproachPath(npc.position, npc.home, npcLeash(npc));
                path && npcTileFree(path->tiles.front(), npc.ref.id)) {
                moveNpc(npc, path->tiles.front());
            }
        }
        if (npc.position == npc.home) {
            npc.returningHome = false;
            npc.health.current = npc.health.maximum;
            npc.contributions.clear();
            npc.nextWanderTick = std::uint64_t{tick_} + content_.findNpc(npc.definition)->wanderTicks;
        }
        return true;
    }
}
