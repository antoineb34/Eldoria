#include "app/ServerRunLoop.h"

#include <algorithm>
#include <limits>
#include <stdexcept>
#include <utility>

#include "game/GameWorld.h"
#include "GameplayGateway.h"
#include "session/Session.h"
#include "TcpSession.h"

namespace eld::elserver
{
    ServerRunLoop::ServerRunLoop(asio::io_context& context, game::GameWorld& world,
                                 std::chrono::milliseconds tickInterval,
                                 std::uint32_t contentCompatibilityId)
        : world_(world), timer_(context), tickInterval_(tickInterval),
          contentCompatibilityId_(contentCompatibilityId)
    {
        if (tickInterval_.count() <= 0 ||
            tickInterval_.count() > std::numeric_limits<std::uint16_t>::max()) {
            throw std::invalid_argument("Invalid server tick interval");
        }
        if (contentCompatibilityId_ == 0) {
            throw std::invalid_argument("Gameplay world requires a content compatibility ID");
        }
    }

    void ServerRunLoop::addConnection(std::shared_ptr<eld::network::TcpSession> transport)
    {
        constexpr std::size_t MaxOpenConnections = 16;
        if (sessions_.size() >= MaxOpenConnections) {
            transport->close("connection limit");
            return;
        }
        sessions_.push_back(Session::attach(std::move(transport), ingress_, contentCompatibilityId_));
    }

    void ServerRunLoop::start()
    {
        nextTick_ = Clock::now() + tickInterval_;
        scheduleNextTick();
    }

    void ServerRunLoop::stop()
    {
        timer_.cancel();
        for (const auto& session : sessions_) {
            session->close("server shutting down");
            if (const auto id = session->playerId()) {
                world_.leave(*id);
            }
        }
        sessions_.clear();
    }

    void ServerRunLoop::scheduleNextTick()
    {
        timer_.expires_at(nextTick_);
        timer_.async_wait([this](const std::error_code& error) {
            if (error) {
                return;
            }
            if (!paused_.load()) tick();
            nextTick_ += tickInterval_;
            const auto now = Clock::now();
            if (nextTick_ <= now) {
                nextTick_ += tickInterval_ * ((now - nextTick_) / tickInterval_ + 1);
            }
            scheduleNextTick();
        });
    }

    void ServerRunLoop::tick()
    {
        const auto now = Clock::now();
        for (const auto& session : sessions_) {
            session->checkHandshakeDeadline(now);
        }
        std::erase_if(sessions_, [this](const auto& session) {
            if (!session->closed()) {
                return false;
            }
            if (const auto id = session->playerId()) {
                world_.leave(*id);
            }
            return true;
        });

        for (const auto& session : sessions_) {
            if (!session->awaitingAdmission()) {
                continue;
            }
            if (const auto player = world_.join()) {
                session->admit(*player, static_cast<std::uint16_t>(tickInterval_.count()));
            } else {
                session->refuse(protocol::JoinRefusal::WorldUnavailable);
            }
        }

        const auto events = advanceGameplayTick(world_, ingress_.take());
        for (const auto& session : sessions_) {
            if (session->active()) {
                session->sendGameplayTick(makeGameplayView(world_, *session->playerId(), events,
                    session->compatibilityId()));
            }
        }
    }
}
