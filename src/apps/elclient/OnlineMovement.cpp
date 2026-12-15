#include "OnlineMovement.h"

#include "PlayerController.h"

#include <cmath>
#include <limits>
#include <utility>

namespace eld::client
{
    std::optional<OnlineMovement::WalkIntent> OnlineMovement::takeReadyWalk(
        eld::world::TilePosition localTile, bool moving) noexcept
    {
        // A confirmed backlog can play independently of a replacement sent from the latest server tile.
        const bool settled = !moving && position_ == localTile;
        if (!position_ || pending_ || predictedStep_ || (!settled && confirmedSteps_.empty())) {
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

    OnlineMovement::SnapshotResult OnlineMovement::apply(
        const eld::protocol::WorldSnapshot& snapshot, eld::world::TilePosition position,
        std::uint32_t interactionSequence)
    {
        const auto previous = std::exchange(position_, position);
        const auto correction = acknowledgeRoute(snapshot, position, interactionSequence);
        const bool moved = previous && *previous != position;
        const bool matchedPrediction = predictedStep_ == position;
        const bool invalidPrediction = predictedStep_ && !matchedPrediction &&
            (moved || correction != Correction::None);
        if (correction == Correction::Diverged || invalidPrediction ||
            (moved && !adjacentPlayerStep(*previous, position))) {
            resetPlayback();
            return {correction == Correction::None ? Correction::Diverged : correction, true};
        }

        if (matchedPrediction) {
            // The controller already started this exact step, even if it is still in flight.
            predictedStep_.reset();
        } else if (moved) {
            confirmedSteps_.push_back(position);
        }
        return {correction};
    }

    OnlineMovement::Correction OnlineMovement::acknowledgeRoute(
        const eld::protocol::WorldSnapshot& snapshot, eld::world::TilePosition position,
        std::uint32_t interactionSequence)
    {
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
        resetPlayback();
    }

    void OnlineMovement::resetPlayback() noexcept
    {
        predictedStep_.reset();
        confirmedSteps_.clear();
    }

    bool OnlineMovement::startStep(PlayerController& controller, const eld::world::TilePosition& localTile,
                                   bool allowPrediction)
    {
        if (!confirmedSteps_.empty()) {
            if (!controller.moveConfirmedTo(confirmedSteps_.front())) {
                return false;
            }
            confirmedSteps_.pop_front();
            return true;
        }
        if (!allowPrediction || predictedStep_ || position_ != localTile) {
            return false;
        }
        const auto next = nextStep();
        if (!next || !controller.moveBy(next->x - localTile.x, next->y - localTile.y)) {
            return false;
        }
        predictedStep_ = next;
        return true;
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

    void RemoteMovement::reset(const eld::world::TilePosition& tile)
    {
        from_ = to_ = tile;
        elapsed_ = 0.0f;
        confirmedSteps_.clear();
    }

    void RemoteMovement::confirm(const eld::world::TilePosition& tile)
    {
        const auto& latest = confirmedSteps_.empty() ? to_ : confirmedSteps_.back();
        if (tile == latest) {
            return;
        }
        if (!adjacentPlayerStep(latest, tile)) {
            reset(tile);
        } else if (moving()) {
            confirmedSteps_.push_back(tile);
        } else {
            to_ = tile;
        }
    }

    void RemoteMovement::advance(float dt, float stepDuration)
    {
        if (!moving()) {
            return;
        }
        elapsed_ += dt;
        while (elapsed_ >= stepDuration) {
            from_ = to_;
            if (confirmedSteps_.empty()) {
                elapsed_ = 0.0f;
                return;
            }
            to_ = confirmedSteps_.front();
            confirmedSteps_.pop_front();
            elapsed_ -= stepDuration;
        }
    }

    Player RemoteMovement::pose(float stepDuration, FacingDirection idleFacing) const
    {
        const float progress = elapsed_ / stepDuration;
        const float x = std::lerp(float(from_.x), float(to_.x), progress) + 0.5f;
        const float y = std::lerp(float(from_.y), float(to_.y), progress) + 0.5f;
        const auto tileX = static_cast<int>(std::floor(x));
        const auto tileY = static_cast<int>(std::floor(y));
        const auto facing = moving() ? eld::world::facingForStep(to_.x - from_.x, to_.y - from_.y) : idleFacing;
        return {{tileX, tileY, to_.plane}, {x - tileX, y - tileY}, facing};
    }
}
