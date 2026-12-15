#include "OnlineMovement.h"

#include <limits>
#include <utility>

namespace eld::client
{
    std::optional<OnlineMovement::WalkIntent> OnlineMovement::takeReadyWalk(
        eld::world::TilePosition localTile, bool moving) noexcept
    {
        if (pending_ || moving || position_ != localTile) {
            return std::nullopt;
        }
        return std::exchange(queuedWalk_, std::nullopt);
    }

    std::optional<eld::protocol::WalkRequest> OnlineMovement::request(
        std::span<const eld::world::TilePosition> route) const
    {
        constexpr auto MaxCoordinate = std::numeric_limits<std::uint16_t>::max();
        if (pending_ || !position_ || route.empty() ||
            route.size() > eld::protocol::MaxWalkSteps) {
            return std::nullopt;
        }

        const auto source = *position_;
        eld::protocol::WalkRequest packet{
            .source = {static_cast<std::uint16_t>(source.x), static_cast<std::uint16_t>(source.y),
                       static_cast<std::uint8_t>(source.plane)}
        };
        packet.steps.reserve(route.size());
        auto previous = source;
        for (const auto& tile : route) {
            const auto dx = tile.x - previous.x;
            const auto dy = tile.y - previous.y;
            if (tile.plane != source.plane || tile.x < 0 || tile.x > MaxCoordinate ||
                tile.y < 0 || tile.y > MaxCoordinate || dx < -1 || dx > 1 ||
                dy < -1 || dy > 1 || (dx == 0 && dy == 0)) {
                return std::nullopt;
            }
            packet.steps.push_back({static_cast<std::int8_t>(dx), static_cast<std::int8_t>(dy)});
            previous = tile;
        }

        return packet;
    }

    void OnlineMovement::predict(std::uint32_t sequence, std::vector<eld::world::TilePosition> route)
    {
        pending_ = Route{sequence, position_.value(), std::move(route)};
    }

    OnlineMovement::Correction OnlineMovement::apply(
        const eld::protocol::WorldSnapshot& snapshot, eld::world::TilePosition position,
        std::uint32_t interactionSequence)
    {
        position_ = position;
        const bool interruptPending = pending_ && pending_->sequence < interactionSequence;
        const bool interruptActive = active_ && active_->sequence < interactionSequence;
        if (interruptPending) {
            pending_.reset();
        }
        if (interruptActive) {
            active_.reset();
        }
        if (interruptPending || interruptActive) {
            return Correction::Interrupted;
        }
        if (pending_ && snapshot.lastWalkSequence == pending_->sequence) {
            active_ = std::move(pending_);
            pending_.reset();
        }
        if (!active_ || active_->sequence != snapshot.lastWalkSequence) {
            return Correction::None;
        }

        const auto steps = snapshot.stepsTaken;
        using enum eld::protocol::WalkOutcome;
        if (snapshot.walkOutcome == Rejected) {
            active_.reset();
            return Correction::Rejected;
        }
        if (snapshot.walkOutcome == Interrupted) {
            active_.reset();
            return Correction::Interrupted;
        }

        if (steps < active_->confirmed || steps > active_->tiles.size() ||
            position != (steps == 0 ? active_->source : active_->tiles[steps - 1])) {
            active_.reset();
            return Correction::Diverged;
        }
        active_->confirmed = steps;
        if (steps == active_->tiles.size()) {
            active_.reset();
        }
        return Correction::None;
    }

    bool OnlineMovement::rejectPending(std::uint32_t sequence) noexcept
    {
        if (!pending_ || pending_->sequence != sequence) {
            return false;
        }
        clearRoute();
        return true;
    }

    void OnlineMovement::clearRoute() noexcept
    {
        pending_.reset();
        active_.reset();
    }

    std::optional<eld::world::TilePosition> OnlineMovement::walkDestination() const noexcept
    {
        const auto& route = pending_ ? pending_ : active_;
        return route ? std::optional{route->tiles.back()} : std::nullopt;
    }

    std::optional<eld::world::TilePosition> OnlineMovement::nextStep() const
    {
        if (pending_) {
            if (position_ == pending_->source) {
                return pending_->tiles.front();
            }
            return std::nullopt;
        }
        if (active_) {
            return active_->tiles[active_->confirmed];
        }
        return std::nullopt;
    }
}
