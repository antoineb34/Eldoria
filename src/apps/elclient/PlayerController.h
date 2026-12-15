#pragma once

#include <deque>
#include <optional>

#include "Player.h"
#include "world/Pathfinder.h"
#include "world/World.h"


namespace eld::client
{

    struct PlayerWalkResult
    {
        eld::world::TilePosition
            source{};

        eld::world::PathResult
            path{};
    };


    struct PlayerMovementUpdate
    {
        bool positionChanged =
            false;

        bool stepCompleted =
            false;

        float remainingTime =
            0.0f;
    };


    class PlayerController
    {
    public:
        PlayerController(
            Player& player,
            const eld::world::World& world,
            const eld::world::Pathfinder& pathfinder
        );


        PlayerWalkResult walkTo(
            const eld::world::TilePosition& destination
        );


        bool moveBy(
            int dx,
            int dy
        );

        bool moveConfirmedTo(const eld::world::TilePosition& destination);


        PlayerMovementUpdate update(
            float dt, float walkDuration = 0.60f
        );


        bool correctTo(
            const eld::world::TilePosition& authoritative
        );


        bool continuePath();


        bool moving() const noexcept;

        bool running() const noexcept;
        const eld::world::TilePosition& destinationTile() const noexcept { return destinationTile_; }
        std::optional<eld::world::TilePosition> walkDestination() const noexcept;

        void setRunning(
            bool running
        ) noexcept;

        bool toggleRunning() noexcept;


    private:
        void beginStep(const eld::world::TilePosition& destination);

        void setFacing(
            int dx,
            int dy
        );


        Player&
            player_;

        const eld::world::World&
            world_;

        const eld::world::Pathfinder&
            pathfinder_;


        std::deque<
            eld::world::TilePosition
        > path_;


        bool moving_ =
            false;

        bool running_ =
            true;


        eld::world::TilePosition
            startTile_{};

        eld::world::TilePosition
            destinationTile_{};


        float elapsed_ =
            0.0f;
    };

}
