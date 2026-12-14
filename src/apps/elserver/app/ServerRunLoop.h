#pragma once

#include <chrono>
#include <cstdint>
#include <memory>
#include <vector>

#include <asio.hpp>

#include "session/GameplayIngress.h"

namespace eld::network
{
    class TcpSession;
}

namespace eld::elserver
{
    class ServerWorld;
    class Session;

    class ServerRunLoop
    {
    public:
        using Clock = std::chrono::steady_clock;
        static constexpr std::chrono::milliseconds DefaultTickInterval{600};

        ServerRunLoop(asio::io_context& context, ServerWorld& world,
                      std::chrono::milliseconds tickInterval = DefaultTickInterval);

        void addConnection(std::shared_ptr<eld::network::TcpSession> transport);
        void start();
        void stop();

    private:
        void scheduleNextTick();
        void tick();

        ServerWorld& world_;
        asio::steady_timer timer_;
        std::chrono::milliseconds tickInterval_;
        Clock::time_point nextTick_;
        GameplayIngress ingress_;
        std::vector<std::shared_ptr<Session>> sessions_;
        std::uint32_t tickNumber_ = 0;
    };
}
