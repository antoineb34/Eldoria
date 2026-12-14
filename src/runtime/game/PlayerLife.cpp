#include "GameWorld.h"

#include <algorithm>
#include <stdexcept>

namespace eld::game
{
    void GameWorld::preparePlayerRespawn()
    {
        const auto safe = [this](const auto& tile) {
            return walkable(tile) && std::ranges::none_of(npcs_, [&](const auto& entry) {
                return withinLeash(entry.second, tile);
            });
        };
        if (content_.playerDeath.respawn) {
            playerRespawn_ = *content_.playerDeath.respawn;
            if (safe(playerRespawn_)) {
                return;
            }
        } else {
            const auto spawn = std::ranges::find_if(spawns_, safe);
            if (spawn != spawns_.end()) {
                playerRespawn_ = *spawn;
                return;
            }
        }
        throw std::invalid_argument("Player respawn must be walkable and outside NPC leashes");
    }

    void GameWorld::defeatPlayer(PlayerRef ref, Player& player, Outcomes& outcomes)
    {
        player.phase = LifePhase::Dying;
        player.respawnTick = std::uint64_t{tick_} + content_.playerDeath.deathTicks;
        if (player.stepsTaken < player.route.size()) {
            player.route.clear();
            player.outcome = WalkOutcome::Interrupted;
        }
        finishInteraction(ref.id, player, OutcomeCode::ActorDead, outcomes);
        combatEvents_.push_back(LifeChanged{tick_, ref, player.phase, player.position});
    }

    void GameWorld::advancePlayerLifecycle()
    {
        for (auto& [id, player] : players_) {
            if (player.phase != LifePhase::Dying || player.respawnTick > tick_) {
                continue;
            }
            ++player.generation;
            player.phase = LifePhase::Alive;
            player.respawnTick = 0;
            player.position = playerRespawn_;
            player.facing = world::FacingDirection::South;
            player.health.current = player.health.maximum;
            combatEvents_.push_back(LifeChanged{
                tick_, PlayerRef{id, player.generation}, player.phase, player.position});
        }
    }
}
