#pragma once

#include <map>
#include <optional>
#include <vector>

#include "Player.h"
#include "world/World.h"

namespace eld::game
{
    class GameWorld
    {
    public:
        GameWorld(eld::world::World world, std::vector<eld::world::TilePosition> spawns,
                    std::size_t playerLimit);

        std::optional<PlayerId> join();
        void leave(PlayerId id);
        void applyWalk(PlayerId id, WalkCommand command);
        void advanceTick();
        std::uint32_t tick() const noexcept { return tick_; }
        const std::map<PlayerId, Player>& players() const noexcept { return players_; }

    private:
        eld::world::World world_;
        std::vector<eld::world::TilePosition> spawns_;
        std::size_t playerLimit_;
        PlayerId nextPlayerId_ = 1;
        std::uint32_t tick_ = 0;
        std::map<PlayerId, Player> players_;
    };
}
