#include "app/ServerRunLoop.h"

#include <algorithm>
#include <iostream>
#include <limits>
#include <map>
#include <stdexcept>
#include <utility>

#include "game/ServerWorld.h"
#include "ProtocolVersion.h"
#include "session/Session.h"
#include "TcpSession.h"

namespace eld::elserver
{
    namespace
    {
        WalkCommand toWorldWalk(const protocol::WalkRequest& request)
        {
            WalkCommand command{request.sequence,
                {request.source.x, request.source.y, request.source.plane}, {}};
            command.route.reserve(request.steps.size());
            auto tile = command.source;
            for (const auto& step : request.steps) {
                tile.x += step.dx;
                tile.y += step.dy;
                command.route.push_back(tile);
            }
            return command;
        }

        protocol::WalkOutcome toWire(WalkOutcome outcome)
        {
            switch (outcome) {
                case WalkOutcome::None: return protocol::WalkOutcome::None;
                case WalkOutcome::Accepted: return protocol::WalkOutcome::Accepted;
                case WalkOutcome::Rejected: return protocol::WalkOutcome::Rejected;
                case WalkOutcome::Interrupted: return protocol::WalkOutcome::Interrupted;
            }
            throw std::logic_error("Invalid server movement outcome");
        }
    }

    ServerRunLoop::ServerRunLoop(asio::io_context& context, ServerWorld& world,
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
        sessions_.push_back(Session::attach(
            std::move(transport), ingress_, protocol::MovementDemoCompatibilityId));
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
            if (tickNumber_ == std::numeric_limits<std::uint32_t>::max()) {
                throw std::runtime_error("Server tick counter exhausted");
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
        ++tickNumber_;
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

        // This checkout still runs the movement-only fixture. The reviewed
        // Gameplay gateway replaces this adapter together with ServerWorld.
        std::map<std::uint32_t, std::vector<protocol::GameplayEvent>> events;
        for (const auto& command : ingress_.take()) {
            if (const auto* duplicate = std::get_if<DuplicateCommand>(&command.value)) {
                events[command.playerId].push_back(protocol::CommandReceipt{
                    tickNumber_, duplicate->sequence, protocol::OutcomeCode::Duplicate});
                continue;
            }
            const auto& request = std::get<protocol::GameplayRequest>(command.value);
            auto outcome = protocol::OutcomeCode::TargetUnavailable;
            if (const auto* walk = std::get_if<protocol::WalkRequest>(&request)) {
                world_.applyWalk(command.playerId, toWorldWalk(*walk));
                outcome = protocol::OutcomeCode::Accepted;
                if (world_.players().at(command.playerId).outcome == WalkOutcome::Rejected) {
                    outcome = protocol::OutcomeCode::InvalidWalk;
                    std::cout << "walk rejected | player=" << command.playerId
                              << " | sequence=" << walk->sequence << std::endl;
                }
            }
            events[command.playerId].push_back(protocol::CommandReceipt{
                tickNumber_, protocol::commandSequence(request), outcome});
        }
        world_.advanceMovement();

        protocol::GameplayTick view;
        view.world.tick = view.owner.tick = view.actors.tick = tickNumber_;
        view.world.players.reserve(world_.players().size());
        view.actors.entries.reserve(world_.players().size());
        for (const auto& [id, player] : world_.players()) {
            const auto& tile = player.position;
            view.world.players.push_back({
                id,
                {static_cast<std::uint16_t>(tile.x), static_cast<std::uint16_t>(tile.y),
                 static_cast<std::uint8_t>(tile.plane)},
                static_cast<protocol::Facing>(player.facing)});
            const auto pose = player.stepsTaken < player.route.size() ?
                protocol::ActorPoseKind::Walk : protocol::ActorPoseKind::Idle;
            view.actors.entries.push_back({id, pose, std::nullopt});
        }
        for (const auto& session : sessions_) {
            if (session->active()) {
                const auto id = *session->playerId();
                const auto& player = world_.players().at(id);
                view.owner.playerId = id;
                view.world.lastWalkSequence = player.lastWalkSequence;
                view.world.walkOutcome = toWire(player.outcome);
                view.world.stepsTaken = static_cast<std::uint16_t>(player.stepsTaken);
                view.events = std::move(events[id]);
                session->sendGameplayTick(view);
            }
        }
    }
}
