#include "NetworkSession.h"

#include <stdexcept>

namespace eld::runtime
{
    void NetworkSession::connect(
        const std::string& host,
        std::uint16_t port)
    {
        transport_.connect(host, port);
    }

    void NetworkSession::update(float)
    {
        if (!transport_.connected())
        {
            throw std::runtime_error("Disconnected from server");
        }
    }

    std::optional<world::TilePosition>
    NetworkSession::playerPosition() const
    {
        return playerPosition_;
    }
}
