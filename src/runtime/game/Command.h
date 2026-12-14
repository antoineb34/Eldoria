#pragma once

#include <cstddef>
#include <cstdint>
#include <variant>
#include <vector>

#include "WorldObject.h"
#include "world/Position.h"

namespace eld::game
{
    using PlayerId = std::uint32_t;
    using CommandSequence = std::uint32_t;
    enum class GroundItemId : std::uint32_t {};

    struct WalkCommand
    {
        CommandSequence sequence = 0;
        world::TilePosition source;
        std::vector<world::TilePosition> route;
    };

    struct ChopCommand
    {
        CommandSequence sequence = 0;
        ObjectRef target;
    };

    struct CancelCommand
    {
        CommandSequence sequence = 0;
        CommandSequence interaction = 0;
    };

    struct DropCommand
    {
        CommandSequence sequence = 0;
        std::size_t slot = 0;
        std::uint64_t inventoryRevision = 0;
        std::uint32_t quantity = 0;
    };

    struct TakeCommand
    {
        CommandSequence sequence = 0;
        GroundItemId target{};
    };

    struct PlayerCommand
    {
        PlayerId player = 0;
        std::variant<WalkCommand, ChopCommand, DropCommand, TakeCommand, CancelCommand> intent;
    };

    enum class OutcomeCode
    {
        Accepted, Completed, AlreadyActive, Duplicate, InvalidSequence, UnknownPlayer,
        InvalidWalk, StaleTarget, TargetUnavailable, WrongPlane, NoRoute, InterruptedRoute,
        TreeLevelRequired, AxeRequired, AxeLevelRequired, InventoryFull, StaleInventory,
        InvalidSlot, InvalidQuantity, GroundCapacity, Cancelled, Replaced
    };

    enum class OutcomePhase { Receipt, Terminal };

    struct CommandOutcome
    {
        PlayerId player = 0;
        CommandSequence sequence = 0;
        OutcomePhase phase = OutcomePhase::Receipt;
        OutcomeCode code = OutcomeCode::Accepted;
        // A repeated interaction retains the initiating command's sequence.
        CommandSequence relatedActionSequence = 0;

        bool operator==(const CommandOutcome&) const = default;
    };
}
