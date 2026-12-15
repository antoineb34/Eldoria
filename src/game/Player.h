#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <variant>
#include <vector>

#include "Command.h"
#include "Inventory.h"
#include "SkillBook.h"
#include "world/Position.h"

namespace eld::game
{
    enum class WalkOutcome
    {
        None, Accepted, Rejected, Interrupted
    };

    struct Approach
    {
        std::vector<world::TilePosition> route;
        std::size_t stepsTaken = 0;
    };

    struct WoodcuttingAction
    {
        ItemId axe{};
        std::uint32_t poseStartTick = 0;
        std::uint64_t nextAttemptTick = 0;
    };

    struct MiningAction
    {
        ItemId pickaxe{};
        std::uint32_t poseStartTick = 0;
        std::uint64_t nextAttemptTick = 0;
    };

    struct LightLogAction
    {
        ItemId tinderbox{};
        std::size_t tinderboxSlot = 0;
        std::size_t logSlot = 0;
        std::uint64_t inventoryRevision = 0;
        std::uint32_t poseStartTick = 0;
        std::uint64_t ignitionTick = 0;
    };

    struct MeleeAction
    {
        Approach approach;
        world::TilePosition plannedTarget;
        bool inRange = false;
    };

    using InteractionTarget = std::variant<ObjectRef, GroundItemId, NpcRef, world::TilePosition>;

    struct Interaction
    {
        CommandSequence sequence = 0;
        std::uint64_t order = 0;
        InteractionTarget target;
        std::variant<Approach, WoodcuttingAction, MeleeAction, MiningAction, LightLogAction> action;
    };

    struct Player
    {
        eld::world::TilePosition position;
        eld::world::FacingDirection facing = eld::world::FacingDirection::South;
        std::vector<eld::world::TilePosition> route;
        std::uint32_t lastWalkSequence = 0;
        WalkOutcome outcome = WalkOutcome::None;
        std::size_t stepsTaken = 0;
        Inventory inventory;
        Equipment equipment;
        SkillBook skills;
        Health health{10, 10};
        LifePhase phase = LifePhase::Alive;
        std::uint32_t generation = 1;
        std::uint64_t nextAttackTick = 0;
        std::uint64_t respawnTick = 0;
        CommandSequence lastCommandSequence = 0;
        std::optional<Interaction> interaction;
    };
}
