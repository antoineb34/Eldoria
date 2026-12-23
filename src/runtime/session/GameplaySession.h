#pragma once

#include <optional>
#include "world/Position.h"

namespace eld::runtime
{
    class GameplaySession
    {
    public:
        virtual ~GameplaySession() = default;

        virtual void update(float deltaTime) = 0;

        virtual std::optional<world::TilePosition>
            playerPosition() const = 0;
    };
}
