#include "app/ServerRunLoop.h"

#include <algorithm>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <utility>

#include "game/GameWorld.h"
#include "session/Session.h"
#include "TcpSession.h"

namespace eld::elserver
{
    ServerRunLoop::ServerRunLoop(asio::io_context& context, game::GameWorld& world,
                                 std::chrono::milliseconds tickInterval)
        : world_(world), timer_(context), tickInterval_(tickInterval)
    {
        if (tickInterval_.count() <= 0 ||
            tickInterval_.count() > std::numeric_limits<std::uint16_t>::max()) {
            throw std::invalid_argument("Invalid server tick interval");
        }
    }

    void ServerRunLoop::addConnection(std::shared_ptr<eld::network::TcpSession> transport)
    {
        constexpr std::size_t MaxOpenConnections = 16;
        if (sessions_.size() >= MaxOpenConnections) {
            transport->close("connection limit");
            return;
        }
        sessions_.push_back(Session::attach(std::move(transport)));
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
            tick();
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
                session->refuse("world has no free spawn");
            }
        }

        std::vector<game::PlayerCommand> commands;
        commands.reserve(sessions_.size());
        for (const auto& session : sessions_) {
            if (auto command = session->takeWalk()) {
                commands.push_back({*session->playerId(), std::move(*command)});
            }
        }
        for (const auto& outcome : world_.advanceTick(std::move(commands))) {
            if (outcome.code == game::OutcomeCode::InvalidWalk) {
                std::cout << "walk rejected | player=" << outcome.player
                          << " | sequence=" << outcome.sequence << std::endl;
            }
        }

        eld::protocol::WorldSnapshot snapshot;
        snapshot.tick = world_.tick();
        snapshot.players.reserve(world_.players().size());
        for (const auto& [id, player] : world_.players()) {
            const auto& tile = player.position;
            snapshot.players.push_back({
                id,
                {static_cast<std::uint16_t>(tile.x), static_cast<std::uint16_t>(tile.y),
                 static_cast<std::uint8_t>(tile.plane)},
                static_cast<eld::protocol::Facing>(player.facing)});
        }
        for (const auto& session : sessions_) {
            if (session->active()) {
                session->sendSnapshot(snapshot, world_.players().at(*session->playerId()));
            }
        }
    }
}
