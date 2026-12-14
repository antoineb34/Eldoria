#include "GameWorld.h"

#include <algorithm>
#include <limits>
#include <stdexcept>
#include <utility>

namespace eld::game
{
    GameWorld::GameWorld(eld::world::World world,
                             std::vector<eld::world::TilePosition> spawns,
                             std::size_t playerLimit)
        : world_(std::move(world)), spawns_(std::move(spawns)), playerLimit_(playerLimit)
    {
        std::erase_if(spawns_, [this](const auto& tile) {
            const auto* region = world_.regionAt(tile);
            return !region || region->collision.blocked(tile);
        });
        if (spawns_.empty()) {
            throw std::runtime_error("GameWorld has no walkable spawn tiles");
        }
    }

    std::optional<PlayerId> GameWorld::join()
    {
        if (players_.size() >= playerLimit_ || nextPlayerId_ == 0) {
            return std::nullopt;
        }

        const auto spawn = std::ranges::find_if(spawns_, [this](const auto& tile) {
            return std::ranges::none_of(players_, [&tile](const auto& entry) {
                return entry.second.position == tile;
            });
        });
        if (spawn == spawns_.end()) {
            return std::nullopt;
        }

        const auto id = nextPlayerId_++;
        players_.emplace(id, Player{.position = *spawn});
        return id;
    }

    void GameWorld::leave(PlayerId id)
    {
        players_.erase(id);
    }

    void GameWorld::applyWalk(PlayerId id, WalkCommand command)
    {
        auto& player = players_.at(id);
        player.lastWalkSequence = command.sequence;
        player.stepsTaken = 0;
        player.route.clear();
        player.outcome = WalkOutcome::Rejected;

        if (command.source != player.position || command.route.empty()) {
            return;
        }

        auto previous = player.position;
        for (const auto& tile : command.route) {
            if (!world_.canMove(previous, tile)) {
                return;
            }
            previous = tile;
        }

        player.route = std::move(command.route);
        player.outcome = WalkOutcome::Accepted;
    }

    void GameWorld::advanceTick()
    {
        if (tick_ == std::numeric_limits<std::uint32_t>::max()) {
            throw std::runtime_error("Simulation tick counter exhausted");
        }
        ++tick_;
        for (auto& [id, player] : players_) {
            if (player.stepsTaken >= player.route.size()) {
                continue;
            }
            const auto& next = player.route[player.stepsTaken];
            if (!world_.canMove(player.position, next)) {
                player.route.clear();
                player.outcome = WalkOutcome::Interrupted;
                continue;
            }

            player.facing = eld::world::facingForStep(
                next.x - player.position.x, next.y - player.position.y);
            player.position = next;
            ++player.stepsTaken;
        }
    }
}
