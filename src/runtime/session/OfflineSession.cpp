#include "OfflineSession.h"

namespace eld::runtime
{
    OfflineSession::OfflineSession(
        world::TilePosition startingPosition)
        : playerPosition_(startingPosition)
    {
    }

    void OfflineSession::update(float)
    {
    }

    std::optional<world::TilePosition>
    OfflineSession::playerPosition() const
    {
        return playerPosition_;
    }
}
