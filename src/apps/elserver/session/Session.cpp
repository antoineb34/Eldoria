#include "session/Session.h"

#include <iostream>
#include <limits>
#include <stdexcept>
#include <utility>

#include "HelloPackets.h"
#include "Opcodes.h"
#include "ProtocolVersion.h"
#include "TcpSession.h"
#include "WalkPackets.h"

namespace eld::elserver
{
    namespace
    {
        eld::protocol::WalkOutcome toWire(game::WalkOutcome outcome)
        {
            switch (outcome) {
                case game::WalkOutcome::None: return eld::protocol::WalkOutcome::None;
                case game::WalkOutcome::Accepted: return eld::protocol::WalkOutcome::Accepted;
                case game::WalkOutcome::Rejected: return eld::protocol::WalkOutcome::Rejected;
                case game::WalkOutcome::Interrupted: return eld::protocol::WalkOutcome::Interrupted;
            }
            throw std::logic_error("Invalid server movement outcome");
        }
    }

    Session::Session(std::shared_ptr<eld::network::TcpSession> transport)
        : transport_(std::move(transport)),
          handshakeDeadline_(std::chrono::steady_clock::now() + std::chrono::seconds(5))
    {
    }

    std::shared_ptr<Session> Session::attach(std::shared_ptr<eld::network::TcpSession> transport)
    {
        auto session = std::shared_ptr<Session>(new Session(std::move(transport)));
        const std::weak_ptr<Session> weakSession = session;
        session->transport_->setPacketHandler([weakSession](const auto& packet) {
            if (const auto active = weakSession.lock()) {
                active->handlePacket(packet);
            }
        });
        session->transport_->setCloseHandler([weakSession](const auto& reason) {
            if (const auto active = weakSession.lock()) {
                active->disconnected(reason);
            }
        });
        return session;
    }

    void Session::handlePacket(const eld::protocol::Packet& packet)
    {
        using namespace eld::protocol;
        const auto opcode = static_cast<ClientOpcode>(packet.opcode);
        if (state_ == State::AwaitHello && opcode == ClientOpcode::Hello) {
            if (decodeClientHello(packet).protocolVersion == ProtocolVersion) {
                state_ = State::JoinPending;
            } else {
                refuse("incompatible protocol version");
            }
            return;
        }

        if (!active() || opcode != ClientOpcode::Walk) {
            throw std::runtime_error("unexpected client opcode " + std::to_string(packet.opcode));
        }

        const auto request = decodeWalkRequest(packet);
        if (pendingWalk_ || lastReceivedSequence_ == std::numeric_limits<std::uint32_t>::max() ||
            request.sequence != lastReceivedSequence_ + 1) {
            throw std::runtime_error("invalid or overlapping WalkRequest sequence");
        }

        game::WalkCommand command;
        command.sequence = request.sequence;
        command.source = {request.source.x, request.source.y, request.source.plane};
        command.route.reserve(request.steps.size());
        auto tile = command.source;
        for (const auto& step : request.steps) {
            tile.x += step.dx;
            tile.y += step.dy;
            command.route.push_back(tile);
        }
        pendingWalk_ = std::move(command);
        lastReceivedSequence_ = request.sequence;
    }

    void Session::checkHandshakeDeadline(std::chrono::steady_clock::time_point now)
    {
        if (state_ == State::AwaitHello && now >= handshakeDeadline_) {
            close("handshake timed out");
        }
    }

    void Session::admit(game::PlayerId id, std::uint16_t tickMilliseconds)
    {
        using namespace eld::protocol;
        playerId_ = id;
        state_ = State::Active;
        if (transport_->send(encode(ServerHello{true, ProtocolVersion})) &&
            transport_->send(encode(WorldJoined{id, tickMilliseconds}))) {
            std::cout << "player joined | id=" << id << std::endl;
        }
    }

    void Session::refuse(const char* reason)
    {
        using namespace eld::protocol;
        state_ = State::Closing;
        transport_->send(encode(ServerHello{false, ProtocolVersion}));
        transport_->closeAfterWrites(reason);
    }

    void Session::close(const char* reason)
    {
        transport_->close(reason);
    }

    void Session::disconnected(const std::string& reason)
    {
        state_ = State::Closed;
        pendingWalk_.reset();
        if (playerId_) {
            std::cout << "player disconnected | id=" << *playerId_ << " | " << reason << std::endl;
        } else {
            std::cout << "connection closed | " << reason << std::endl;
        }
    }

    std::optional<game::WalkCommand> Session::takeWalk()
    {
        return std::exchange(pendingWalk_, std::nullopt);
    }

    void Session::sendSnapshot(eld::protocol::WorldSnapshot& snapshot, const game::Player& player)
    {
        snapshot.lastWalkSequence = player.lastWalkSequence;
        snapshot.walkOutcome = toWire(player.outcome);
        snapshot.stepsTaken = static_cast<std::uint16_t>(player.stepsTaken);
        transport_->send(eld::protocol::encode(snapshot));
    }
}
