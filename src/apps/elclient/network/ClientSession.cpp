#include "network/ClientSession.h"

#include <algorithm>
#include <stdexcept>
#include <utility>

#include "HelloPackets.h"
#include "Opcodes.h"
#include "ProtocolVersion.h"

namespace eld::client
{
    ClientSession::ClientSession()
    {
        transport_.setPacketHandler([this](const auto& packet) { handlePacket(packet); });
        transport_.setCloseHandler([this](const auto& reason) {
            const std::scoped_lock lock(mutex_);
            messages_.push_back(Disconnected{reason});
        });
    }

    ClientSession::~ClientSession()
    {
        stop();
    }

    void ClientSession::connect(const std::string& host, std::uint16_t port)
    {
        transport_.connect(host, port);
        if (!transport_.send(eld::protocol::encode(
                eld::protocol::ClientHello{eld::protocol::ProtocolVersion}))) {
            throw std::runtime_error("could not send ClientHello");
        }
    }

    void ClientSession::stop()
    {
        transport_.stop();
    }

    bool ClientSession::sendWalk(const eld::protocol::WalkRequest& request)
    {
        auto frame = eld::protocol::encode(request);
        lastSentSequence_ = request.sequence;
        return transport_.send(std::move(frame));
    }

    std::deque<ServerMessage> ClientSession::takeMessages()
    {
        const std::scoped_lock lock(mutex_);
        return std::exchange(messages_, {});
    }

    void ClientSession::enqueue(ServerMessage message)
    {
        constexpr std::size_t MaxPendingMessages = 64;
        const std::scoped_lock lock(mutex_);
        if (!messages_.empty()) {
            auto* previous = std::get_if<eld::protocol::WorldSnapshot>(&messages_.back());
            const auto* next = std::get_if<eld::protocol::WorldSnapshot>(&message);
            // Slow world or renderer startup can accumulate idle ticks. Changes in
            // roster, positions, and movement outcomes keep their place in the queue.
            if (previous && next && previous->players == next->players &&
                previous->lastWalkSequence == next->lastWalkSequence &&
                previous->walkOutcome == next->walkOutcome &&
                previous->stepsTaken == next->stepsTaken) {
                previous->tick = next->tick;
                return;
            }
        }
        if (messages_.size() == MaxPendingMessages) {
            throw std::runtime_error("client receive queue limit");
        }
        messages_.push_back(std::move(message));
    }

    void ClientSession::handlePacket(const eld::protocol::Packet& packet)
    {
        using namespace eld::protocol;
        const auto opcode = static_cast<ServerOpcode>(packet.opcode);
        if (state_ == State::AwaitHello && opcode == ServerOpcode::Hello) {
            const auto reply = decodeServerHello(packet);
            if (reply.protocolVersion != ProtocolVersion) {
                throw std::runtime_error("incompatible protocol version");
            }
            if (!reply.accepted) {
                throw std::runtime_error("server declined admission");
            }
            state_ = State::AwaitJoin;
            return;
        }
        if (state_ == State::AwaitJoin && opcode == ServerOpcode::WorldJoined) {
            const auto join = decodeWorldJoined(packet);
            selfId_ = join.selfId;
            state_ = State::AwaitSnapshot;
            enqueue(join);
            return;
        }
        if ((state_ == State::AwaitSnapshot || state_ == State::Active) &&
            opcode == ServerOpcode::WorldSnapshot) {
            auto snapshot = decodeWorldSnapshot(packet);
            if (snapshot.tick <= lastTick_ ||
                snapshot.lastWalkSequence < lastWalkSequence_ ||
                snapshot.lastWalkSequence > lastSentSequence_.load() ||
                std::ranges::find(snapshot.players, selfId_, &PlayerState::playerId) ==
                    snapshot.players.end()) {
                throw std::runtime_error("WorldSnapshot has invalid tick, acknowledgment, or self ID");
            }
            state_ = State::Active;
            lastTick_ = snapshot.tick;
            lastWalkSequence_ = snapshot.lastWalkSequence;
            enqueue(std::move(snapshot));
            return;
        }
        throw std::runtime_error("unexpected server opcode " + std::to_string(packet.opcode));
    }
}
