#include "session/Session.h"

#include <iostream>
#include <stdexcept>
#include <utility>

#include "Opcodes.h"
#include "ProtocolVersion.h"
#include "TcpSession.h"
#include "session/GameplayIngress.h"

namespace eld::elserver
{
    Session::Session(std::shared_ptr<eld::network::TcpSession> transport,
                     GameplayIngress& ingress, std::uint32_t compatibilityId)
        : transport_(std::move(transport)), ingress_(ingress), compatibilityId_(compatibilityId),
          handshakeDeadline_(std::chrono::steady_clock::now() + std::chrono::seconds(5))
    {
        if (compatibilityId_ == 0) {
            throw std::invalid_argument("Gameplay session requires a content compatibility ID");
        }
    }

    std::shared_ptr<Session> Session::attach(
        std::shared_ptr<eld::network::TcpSession> transport,
        GameplayIngress& ingress, std::uint32_t compatibilityId)
    {
        auto session = std::shared_ptr<Session>(new Session(std::move(transport), ingress, compatibilityId));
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
            if (decodeClientHello(packet).protocolVersion != ProtocolVersion) {
                state_ = State::Closing;
                transport_->send(encode(ServerHello{false, ProtocolVersion}));
                transport_->closeAfterWrites("incompatible protocol version");
            } else {
                state_ = State::AwaitContent;
            }
            return;
        }

        if (state_ == State::AwaitContent && opcode == ClientOpcode::ContentHello) {
            if (decodeContentHello(packet).compatibilityId != compatibilityId_) {
                refuse(JoinRefusal::IncompatibleContent);
            } else {
                state_ = State::JoinPending;
            }
            return;
        }

        if (!active()) {
            throw std::runtime_error("unexpected pre-admission opcode " + std::to_string(packet.opcode));
        }
        if ((opcode == ClientOpcode::Mine || opcode == ClientOpcode::LightLog) &&
            compatibilityId_ != SkillingDraftContentId) {
            throw std::runtime_error("skilling request requires the skilling draft content profile");
        }
        switch (ingress_.enqueue(*playerId_, decodeGameplayRequest(packet))) {
            case GameplayIngress::Result::Enqueued: return;
            case GameplayIngress::Result::InvalidSequence:
                throw std::runtime_error("gameplay command sequence gap");
            case GameplayIngress::Result::Full:
                close("gameplay command queue limit");
                return;
        }
    }

    void Session::checkHandshakeDeadline(std::chrono::steady_clock::time_point now)
    {
        if ((state_ == State::AwaitHello || state_ == State::AwaitContent) &&
            now >= handshakeDeadline_) {
            close("handshake timed out");
        }
    }

    void Session::admit(std::uint32_t id, std::uint16_t tickMilliseconds)
    {
        using namespace eld::protocol;
        if (!awaitingAdmission()) {
            throw std::logic_error("Gameplay session is not awaiting admission");
        }
        playerId_ = id;
        state_ = State::Active;
        if (transport_->send(encode(ServerHello{true, ProtocolVersion})) &&
            transport_->send(encode(WorldJoined{id, tickMilliseconds}))) {
            std::cout << "player joined | id=" << id << std::endl;
        }
    }

    void Session::refuse(eld::protocol::JoinRefusal reason)
    {
        using namespace eld::protocol;
        state_ = State::Closing;
        transport_->send(encode(reason));
        transport_->closeAfterWrites(joinRefusalMessage(reason));
    }

    void Session::close(const char* reason)
    {
        transport_->close(reason);
    }

    void Session::disconnected(const std::string& reason)
    {
        state_ = State::Closed;
        if (playerId_) {
            ingress_.discard(*playerId_);
            std::cout << "player disconnected | id=" << *playerId_ << " | " << reason << std::endl;
        } else {
            std::cout << "connection closed | " << reason << std::endl;
        }
    }

    bool Session::sendGameplayTick(const eld::protocol::GameplayTick& tick)
    {
        if (!active()) {
            return false;
        }
        if (tick.owner.playerId != playerId_) {
            throw std::logic_error("Gameplay tick recipient does not match its owner state");
        }
        if (tick.skilling.has_value() != (compatibilityId_ == eld::protocol::SkillingDraftContentId)) {
            throw std::logic_error("Gameplay tick does not match its content profile");
        }
        try {
            return transport_->send(eld::protocol::encodeGameplayTick(tick));
        } catch (const std::length_error&) {
            close("gameplay tick exceeds transport budget");
            return false;
        }
    }
}
