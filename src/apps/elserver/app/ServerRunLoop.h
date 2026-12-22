#pragma once

#include <atomic>
#include <chrono>
#include <memory>
#include <vector>

#include <asio.hpp>

#include "ProtocolVersion.h"
#include "session/GameplayIngress.h"

namespace eld::network
{
    class TcpSession;
}

namespace eld::game
{
    class GameWorld;
}

namespace eld::elserver
{
    class Session;

    class ServerRunLoop
    {
    public:
        using Clock = std::chrono::steady_clock;
        static constexpr std::chrono::milliseconds DefaultTickInterval{600};

        ServerRunLoop(asio::io_context& context, game::GameWorld& world,
                      std::chrono::milliseconds tickInterval = DefaultTickInterval,
                      std::uint32_t contentCompatibilityId = protocol::MovementDemoCompatibilityId);

        void addConnection(std::shared_ptr<eld::network::TcpSession> transport);
        void start();
        void stop();
        // Safe from the editor thread. Network I/O stays live while the
        // private simulation clock is suspended at a tick boundary.
        void pause(bool paused) noexcept { paused_.store(paused); }

    private:
        void scheduleNextTick();
        void tick();

        game::GameWorld& world_;
        asio::steady_timer timer_;
        std::chrono::milliseconds tickInterval_;
        Clock::time_point nextTick_;
        GameplayIngress ingress_;
        std::vector<std::shared_ptr<Session>> sessions_;
        std::uint32_t contentCompatibilityId_;
        std::atomic_bool paused_{false};
    };
}
