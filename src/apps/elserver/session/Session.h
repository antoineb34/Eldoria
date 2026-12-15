#pragma once

#include <chrono>
#include <memory>
#include <optional>
#include <string>

#include "GameplayTick.h"
#include "HelloPackets.h"

namespace eld::network
{
    class TcpSession;
}

namespace eld::elserver
{
    class GameplayIngress;

    class Session
    {
    public:
        static std::shared_ptr<Session> attach(
            std::shared_ptr<eld::network::TcpSession> transport,
            GameplayIngress& ingress, std::uint32_t compatibilityId);

        bool awaitingAdmission() const noexcept { return state_ == State::JoinPending; }
        std::uint32_t compatibilityId() const noexcept { return compatibilityId_; }
        bool active() const noexcept { return state_ == State::Active; }
        bool closed() const noexcept { return state_ == State::Closed; }
        std::optional<std::uint32_t> playerId() const noexcept { return playerId_; }

        void checkHandshakeDeadline(std::chrono::steady_clock::time_point now);
        void admit(std::uint32_t id, std::uint16_t tickMilliseconds);
        void refuse(eld::protocol::JoinRefusal reason);
        void close(const char* reason);
        bool sendGameplayTick(const eld::protocol::GameplayTick& tick);

    private:
        enum class State { AwaitHello, AwaitContent, JoinPending, Active, Closing, Closed };

        Session(std::shared_ptr<eld::network::TcpSession> transport,
                GameplayIngress& ingress, std::uint32_t compatibilityId);
        void handlePacket(const eld::protocol::Packet& packet);
        void disconnected(const std::string& reason);

        std::shared_ptr<eld::network::TcpSession> transport_;
        GameplayIngress& ingress_;
        std::uint32_t compatibilityId_;
        std::chrono::steady_clock::time_point handshakeDeadline_;
        State state_ = State::AwaitHello;
        std::optional<std::uint32_t> playerId_;
    };
}
