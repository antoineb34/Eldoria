#pragma once

#include "GameplaySession.h"

namespace eld::runtime
{
    class OfflineSession final : public GameplaySession
    {
    public:
        explicit OfflineSession(world::TilePosition startingPosition);

        void update(float deltaTime) override;

        std::optional<world::TilePosition>
            playerPosition() const override;

    private:
        world::TilePosition playerPosition_;
    };
}
