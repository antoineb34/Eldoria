#pragma once

#include <chrono>
#include <memory>
#include <optional>

#include "game/Player.h"
#include "WorldPackets.h"

namespace eld::network
{
    class TcpSession;
}

namespace eld::elserver
{
    class Session
    {
    public:
        static std::shared_ptr<Session> attach(std::shared_ptr<eld::network::TcpSession> transport);

        bool awaitingAdmission() const noexcept { return state_ == State::JoinPending; }
        bool active() const noexcept { return state_ == State::Active; }
        bool closed() const noexcept { return state_ == State::Closed; }
        std::optional<game::PlayerId> playerId() const noexcept { return playerId_; }

        void checkHandshakeDeadline(std::chrono::steady_clock::time_point now);
        void admit(game::PlayerId id, std::uint16_t tickMilliseconds);
        void refuse(const char* reason);
        void close(const char* reason);

        std::optional<game::WalkCommand> takeWalk();
        void sendSnapshot(eld::protocol::WorldSnapshot& snapshot, const game::Player& player);

    private:
        enum class State
        {
            AwaitHello, JoinPending, Active, Closing, Closed
        };

        explicit Session(std::shared_ptr<eld::network::TcpSession> transport);
        void handlePacket(const eld::protocol::Packet& packet);
        void disconnected(const std::string& reason);

        std::shared_ptr<eld::network::TcpSession> transport_;
        std::chrono::steady_clock::time_point handshakeDeadline_;
        State state_ = State::AwaitHello;
        std::optional<game::PlayerId> playerId_;
        std::optional<game::WalkCommand> pendingWalk_;
        std::uint32_t lastReceivedSequence_ = 0;
    };
}
