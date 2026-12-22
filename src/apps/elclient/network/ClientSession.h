#pragma once

#include <atomic>
#include <deque>
#include <mutex>
#include <optional>
#include <string>
#include <variant>

#include "GameplayTick.h"
#include "ProtocolVersion.h"
#include "TcpClient.h"

namespace eld::client
{
    struct Disconnected
    {
        std::string reason;
    };

    using ServerMessage = std::variant<
        eld::protocol::WorldJoined, eld::protocol::GameplayTick, Disconnected>;

    class ClientSession
    {
    public:
        explicit ClientSession(
            std::uint32_t compatibilityId = eld::protocol::MovementDemoCompatibilityId);
        ~ClientSession();

        void connect(const std::string& host, std::uint16_t port);
        void stop();
        std::uint32_t compatibilityId() const noexcept { return compatibilityId_; }
        // The main thread submits all commands. The return value correlates a queued request.
        std::optional<std::uint32_t> sendGameplay(eld::protocol::GameplayRequest request);
        std::uint32_t lastSentSequence() const noexcept { return lastSentSequence_.load(); }
        std::deque<ServerMessage> takeMessages();

    private:
        enum class State { AwaitHello, AwaitJoin, Ticks };

        void handlePacket(const eld::protocol::Packet& packet);
        void acceptTick(eld::protocol::GameplayTick tick);
        void enqueue(ServerMessage message);

        eld::network::TcpClient transport_;
        const std::uint32_t compatibilityId_;
        std::mutex mutex_;
        std::deque<ServerMessage> messages_;
        std::atomic<std::uint32_t> lastSentSequence_ = 0;
        std::atomic_bool gameplayReady_ = false;
        eld::protocol::GameplayTickDecoder tickDecoder_;
        State state_ = State::AwaitHello;
        std::uint32_t selfId_ = 0;
        std::uint32_t lastWalkSequence_ = 0;
    };
}
