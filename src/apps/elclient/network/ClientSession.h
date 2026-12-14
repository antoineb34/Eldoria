#pragma once

#include <atomic>
#include <deque>
#include <mutex>
#include <string>
#include <variant>

#include "TcpClient.h"
#include "WalkPackets.h"
#include "WorldPackets.h"

namespace eld::client
{
    struct Disconnected
    {
        std::string reason;
    };

    using ServerMessage = std::variant<
        eld::protocol::WorldJoined, eld::protocol::WorldSnapshot, Disconnected>;

    class ClientSession
    {
    public:
        ClientSession();
        ~ClientSession();

        void connect(const std::string& host, std::uint16_t port);
        void stop();
        bool sendWalk(const eld::protocol::WalkRequest& request);
        std::deque<ServerMessage> takeMessages();

    private:
        enum class State { AwaitHello, AwaitJoin, AwaitSnapshot, Active };

        void handlePacket(const eld::protocol::Packet& packet);
        void enqueue(ServerMessage message);

        eld::network::TcpClient transport_;
        std::mutex mutex_;
        std::deque<ServerMessage> messages_;
        std::atomic<std::uint32_t> lastSentSequence_ = 0;
        State state_ = State::AwaitHello;
        std::uint32_t selfId_ = 0;
        std::uint32_t lastTick_ = 0;
        std::uint32_t lastWalkSequence_ = 0;
    };
}
