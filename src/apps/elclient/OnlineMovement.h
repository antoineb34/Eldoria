#pragma once

#include <optional>
#include <span>
#include <vector>

#include "WalkPackets.h"
#include "WorldPackets.h"
#include "world/Position.h"

namespace eld::client
{
    class OnlineMovement
    {
    public:
        enum class Correction { None, Rejected, Interrupted, Diverged };

        const std::optional<eld::world::TilePosition>& position() const noexcept { return position_; }
        bool awaitingReply() const noexcept { return pending_.has_value(); }

        std::optional<eld::protocol::WalkRequest> request(
            std::span<const eld::world::TilePosition> route) const;
        void predict(std::uint32_t sequence, std::vector<eld::world::TilePosition> route);
        Correction apply(const eld::protocol::WorldSnapshot& snapshot, eld::world::TilePosition position,
                         std::uint32_t interactionSequence = 0);
        bool rejectPending(std::uint32_t sequence) noexcept;
        void clearRoute() noexcept;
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

        std::optional<eld::world::TilePosition> position_;
        std::optional<Route> pending_;
        std::optional<Route> active_;
    };
}
