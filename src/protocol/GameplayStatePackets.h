#pragma once

#include <array>
#include <cstddef>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "InteractionPackets.h"
#include "WorldPackets.h"

namespace eld::protocol
{
    inline constexpr std::size_t InventorySlots = 28;
    inline constexpr std::size_t MaxPlacementKeyBytes = 128;
    inline constexpr std::size_t MaxGameplayPages = 8;

    struct ItemStackState
    {
        std::uint32_t itemId = 0;
        std::uint32_t quantity = 0;

        bool operator==(const ItemStackState&) const = default;
    };

    enum class ActionKind : std::uint8_t { None, Chop, Take, Attack };
    enum class ActionPhase : std::uint8_t { Idle, Approaching, Working };

    struct ActionStatus
    {
        ActionKind kind = ActionKind::None;
        ActionPhase phase = ActionPhase::Idle;
        std::uint32_t sequence = 0;

        bool operator==(const ActionStatus&) const = default;
    };

    struct OwnerState
    {
        std::uint32_t tick = 0;
        std::uint32_t playerId = 0;
        std::uint64_t inventoryRevision = 0;
        std::array<std::optional<ItemStackState>, InventorySlots> inventory;
        std::uint32_t woodcuttingExperience = 0;
        std::uint8_t woodcuttingLevel = 1;
        ActionStatus action;
    };

    enum class ActorPoseKind : std::uint8_t { Idle, Walk, Approach, Chop };

    struct ChopPose
    {
        std::uint32_t actionSequence = 0;
        std::uint32_t axeItemId = 0;
        std::uint32_t startTick = 0;

        bool operator==(const ChopPose&) const = default;
    };

    struct ActorPose
    {
        std::uint32_t playerId = 0;
        ActorPoseKind kind = ActorPoseKind::Idle;
        std::optional<ChopPose> chop;

        bool operator==(const ActorPose&) const = default;
    };

    struct ActorPoses
    {
        std::uint32_t tick = 0;
        std::vector<ActorPose> entries;
    };

    enum class ObjectStage : std::uint8_t { Ready, Depleted };

    struct WorldObjectState
    {
        ObjectRef ref;
        std::uint32_t treeId = 0;
        std::string placementKey;
        Tile anchor;
        std::uint8_t width = 1;
        std::uint8_t length = 1;
        ObjectStage stage = ObjectStage::Ready;

        bool operator==(const WorldObjectState&) const = default;
    };

    struct GroundItemState
    {
        std::uint32_t groundItemId = 0;
        ItemStackState stack;
        Tile tile;

        bool operator==(const GroundItemState&) const = default;
    };

    struct VisibleObjects
    {
        std::uint32_t tick = 0;
        std::uint16_t pageIndex = 0;
        std::uint16_t pageCount = 1;
        std::vector<WorldObjectState> entries;
    };

    struct VisibleGroundItems
    {
        std::uint32_t tick = 0;
        std::uint16_t pageIndex = 0;
        std::uint16_t pageCount = 1;
        std::vector<GroundItemState> entries;
    };

    struct RockState
    {
        ObjectRef ref;
        std::uint32_t definitionId = 0;
        Tile anchor;
        std::uint8_t width = 0;
        std::uint8_t length = 0;
        ObjectStage stage = ObjectStage::Ready;
        std::string placementKey;

        bool operator==(const RockState&) const = default;
    };

    enum class WorkKind : std::uint8_t { Mine, LightLog };

    struct WorkPose
    {
        std::uint32_t playerId = 0;
        WorkKind kind = WorkKind::Mine;
        std::uint32_t actionSequence = 0;
        std::uint32_t toolItemId = 0;
        std::uint32_t poseStartTick = 0;

        bool operator==(const WorkPose&) const = default;
    };

    struct FireState
    {
        std::uint32_t id = 0;
        Tile tile;
        std::uint32_t startTick = 0;
        std::uint64_t expiryTick = 0;

        bool operator==(const FireState&) const = default;
    };

    struct SkillingView
    {
        std::uint32_t ownerId = 0;
        std::uint32_t miningExperience = 0;
        std::uint8_t miningLevel = 1;
        std::uint32_t firemakingExperience = 0;
        std::uint8_t firemakingLevel = 1;
        std::vector<RockState> rocks;
        std::vector<WorkPose> poses;
        std::vector<FireState> fires;

        bool operator==(const SkillingView&) const = default;
    };

    std::vector<std::uint8_t> encodeSkillingView(std::uint32_t tick, const SkillingView& view);
    std::pair<std::uint32_t, SkillingView> decodeSkillingView(const Packet& packet);

    struct TickComplete
    {
        std::uint32_t tick = 0;
    };

    constexpr std::size_t encodedSize(const GroundItemState&) noexcept { return 17; }
    inline std::size_t encodedSize(const WorldObjectState& object) noexcept
    {
        return 25 + object.placementKey.size();
    }

    std::vector<std::uint8_t> encode(const OwnerState& state);
    std::vector<std::uint8_t> encode(const ActorPoses& state);
    std::vector<std::uint8_t> encode(const VisibleObjects& state);
    std::vector<std::uint8_t> encode(const VisibleGroundItems& state);
    std::vector<std::uint8_t> encode(const TickComplete& state);

    OwnerState decodeOwnerState(const Packet& packet);
    ActorPoses decodeActorPoses(const Packet& packet);
    VisibleObjects decodeVisibleObjects(const Packet& packet);
    VisibleGroundItems decodeVisibleGroundItems(const Packet& packet);
    TickComplete decodeTickComplete(const Packet& packet);
}
