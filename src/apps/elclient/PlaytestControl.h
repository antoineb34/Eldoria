#pragma once

#include "GameplayInterfaceAdapter.h"

#include <deque>
#include <nlohmann/json_fwd.hpp>

namespace eld::world { class World; }

namespace eld::client::playtest {

// Keep events across frames without retaining whole world snapshots or a
// command journal. Each client has an independent history and server clock.
class EventLog {
public:
    void record(const protocol::GameplayTick& tick);
    nlohmann::json events() const;
    std::uint32_t discardedThrough() const noexcept { return discardedThrough_; }

private:
    using Event = std::variant<protocol::GameplayEvent, protocol::CombatEvent>;
    std::deque<Event> recent_;
    std::uint32_t discardedThrough_ = 0;
};

using Action = std::variant<world::TilePosition, GameplayIntent>;

// Resolve IDs against the same complete, confirmed view that feeds the UI.
// A result is only a proposed client action. The server decides its outcome.
Action resolveAction(const nlohmann::json& input, const protocol::GameplayTick& tick,
                     const app::content::ProjectContent& project, std::uint32_t skillingSequence);

nlohmann::json inspect(const protocol::GameplayTick& tick,
                       const app::content::ProjectContent& project, const world::World& world,
                       const EventLog& history, std::uint32_t skillingSequence, int radius);

}
