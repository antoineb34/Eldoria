#include "network/ClientSession.h"

#include <limits>
#include <stdexcept>
#include <type_traits>
#include <utility>

#include "HelloPackets.h"
#include "Opcodes.h"

namespace eld::client
{
    ClientSession::ClientSession(std::uint32_t compatibilityId)
        : compatibilityId_(compatibilityId),
          tickDecoder_(compatibilityId == eld::protocol::SkillingDraftContentId)
    {
        if (compatibilityId_ == 0) {
            throw std::invalid_argument("Gameplay client requires a content compatibility ID");
        }
        transport_.setPacketHandler([this](const auto& packet) { handlePacket(packet); });
        transport_.setCloseHandler([this](const auto& reason) {
            gameplayReady_ = false;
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
        using namespace eld::protocol;
        transport_.connect(host, port);
        if (!transport_.send(encode(ClientHello{ProtocolVersion})) ||
            !transport_.send(encode(ContentHello{compatibilityId_}))) {
            throw std::runtime_error("could not send gameplay handshake");
        }
    }

    void ClientSession::stop()
    {
        transport_.stop();
        gameplayReady_ = false;
    }

    std::optional<std::uint32_t> ClientSession::sendGameplay(eld::protocol::GameplayRequest request)
    {
        const auto last = lastSentSequence_.load();
        if (!gameplayReady_ || last == std::numeric_limits<std::uint32_t>::max()) {
            return std::nullopt;
        }
        const auto sequence = last + 1;
        eld::protocol::setCommandSequence(request, sequence);
        auto frame = eld::protocol::encode(request);
        lastSentSequence_ = sequence;
        if (!transport_.send(std::move(frame))) {
            gameplayReady_ = false;
            return std::nullopt;
        }
        return sequence;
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
            const auto* previous = std::get_if<eld::protocol::GameplayTick>(&messages_.back());
            const auto* next = std::get_if<eld::protocol::GameplayTick>(&message);
            if (previous && next && eld::protocol::sameGameplayState(*previous, *next)) {
                messages_.back() = std::move(message);
                return;
            }
        }
        if (messages_.size() == MaxPendingMessages) {
            throw std::runtime_error("client receive queue limit");
        }
        const bool complete = std::holds_alternative<eld::protocol::GameplayTick>(message);
        messages_.push_back(std::move(message));
        if (complete) {
            gameplayReady_ = true;
        }
    }

    void ClientSession::handlePacket(const eld::protocol::Packet& packet)
    {
        using namespace eld::protocol;
        const auto opcode = static_cast<ServerOpcode>(packet.opcode);
        if (state_ == State::AwaitHello) {
            if (opcode == ServerOpcode::JoinRefusal) {
                throw std::runtime_error(joinRefusalMessage(decodeJoinRefusal(packet)));
            }
            const auto hello = decodeServerHello(packet);
            if (hello.protocolVersion != ProtocolVersion) {
                throw std::runtime_error("incompatible server protocol version");
            }
            if (!hello.accepted) {
                throw std::runtime_error("server refused admission");
            }
            state_ = State::AwaitJoin;
            return;
        }
        if (state_ == State::AwaitJoin) {
            const auto join = decodeWorldJoined(packet);
            selfId_ = join.selfId;
            state_ = State::Ticks;
            enqueue(join);
            return;
        }
        if (auto tick = tickDecoder_.accept(packet)) {
            acceptTick(std::move(*tick));
        }
    }

    void ClientSession::acceptTick(eld::protocol::GameplayTick tick)
    {
        using namespace eld::protocol;
        const auto lastSent = lastSentSequence_.load();
        if (tick.owner.playerId != selfId_ || tick.owner.action.sequence > lastSent ||
            tick.world.lastWalkSequence < lastWalkSequence_ ||
            tick.world.lastWalkSequence > lastSent) {
            throw std::runtime_error("Gameplay tick has an invalid recipient or acknowledgment");
        }
        for (const auto& event : tick.events) {
            const auto sequence = std::visit([](const auto& outcome) {
                using Event = std::decay_t<decltype(outcome)>;
                if constexpr (std::is_same_v<Event, CommandReceipt>) {
                    return outcome.sequence;
                } else {
                    return outcome.actionSequence;
                }
            }, event);
            if (sequence > lastSent) {
                throw std::runtime_error("Gameplay outcome references an unsent command");
            }
        }

        lastWalkSequence_ = tick.world.lastWalkSequence;
        enqueue(std::move(tick));
    }
}
