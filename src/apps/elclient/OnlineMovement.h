#pragma once

#include <deque>
#include <optional>
#include <span>
#include <vector>

#include "WalkPackets.h"
#include "WorldPackets.h"
#include "Player.h"

namespace eld::client
{
    class PlayerController;

    class OnlineMovement
    {
    public:
        enum class Correction { None, Rejected, Interrupted, Diverged };

        struct SnapshotResult
        {
            Correction correction = Correction::None;
            bool resetPosition = false;
        };

        struct WalkIntent
        {
            eld::world::TilePosition destination;
            bool adjacentOnly = false;
        };

        void queueWalk(WalkIntent intent) noexcept { queuedWalk_ = intent; }
        void discardQueuedWalk() noexcept { queuedWalk_.reset(); }
        std::optional<WalkIntent> takeReadyWalk(eld::world::TilePosition localTile, bool moving) noexcept;

        const std::optional<eld::world::TilePosition>& position() const noexcept { return position_; }
        bool awaitingReply() const noexcept { return pending_.has_value(); }

        std::optional<eld::protocol::WalkRequest> request(
            std::span<const eld::world::TilePosition> route) const;
        void predict(std::uint32_t sequence, std::vector<eld::world::TilePosition> route);
        SnapshotResult apply(const eld::protocol::WorldSnapshot& snapshot, eld::world::TilePosition position,
                             std::uint32_t interactionSequence = 0);
        bool rejectPending(std::uint32_t sequence) noexcept;
        void clearRoute() noexcept;
        void resetPlayback() noexcept;
        bool startStep(PlayerController& controller, const eld::world::TilePosition& localTile, bool allowPrediction);
        std::optional<eld::world::TilePosition> nextStep() const;
        std::optional<eld::world::TilePosition> walkDestination() const noexcept;

    private:
        struct Route
        {
            std::uint32_t sequence;
            eld::world::TilePosition source;
            std::vector<eld::world::TilePosition> tiles;
            std::size_t confirmed = 0;
        };

        Correction acknowledgeRoute(const eld::protocol::WorldSnapshot& snapshot,
                                    eld::world::TilePosition position, std::uint32_t interactionSequence);

        std::optional<eld::world::TilePosition> position_;
        std::optional<WalkIntent> queuedWalk_;
        std::optional<Route> pending_;
        std::optional<Route> active_;
        std::optional<eld::world::TilePosition> predictedStep_;
        std::deque<eld::world::TilePosition> confirmedSteps_;
    };

    class RemoteMovement
    {
    public:
        void reset(const eld::world::TilePosition& tile);
        void confirm(const eld::world::TilePosition& tile);
        void advance(float dt, float stepDuration);
        bool moving() const noexcept { return from_ != to_; }
        int plane() const noexcept { return to_.plane; }
        Player pose(float stepDuration, FacingDirection idleFacing) const;

    private:
        eld::world::TilePosition from_;
        eld::world::TilePosition to_;
        float elapsed_ = 0.0f;
        std::deque<eld::world::TilePosition> confirmedSteps_;
    };
}
