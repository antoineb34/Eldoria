#pragma once

#include <cstdint>
#include <variant>
#include <vector>

#include "WalkPackets.h"

namespace eld::protocol
{
    struct ContentHello
    {
        std::uint32_t compatibilityId = 0;
    };

    struct ObjectRef
    {
        std::uint32_t id = 0;
        std::uint64_t revision = 0;

        bool operator==(const ObjectRef&) const = default;
    };

    struct ChopRequest
    {
        std::uint32_t sequence = 0;
        ObjectRef target;

        bool operator==(const ChopRequest&) const = default;
    };

    struct TakeRequest
    {
        std::uint32_t sequence = 0;
        std::uint32_t groundItemId = 0;

        bool operator==(const TakeRequest&) const = default;
    };

    struct DropRequest
    {
        std::uint32_t sequence = 0;
        std::uint8_t slot = 0;
        std::uint64_t inventoryRevision = 0;
        std::uint32_t quantity = 0;

        bool operator==(const DropRequest&) const = default;
    };

    struct CancelActionRequest
    {
        std::uint32_t sequence = 0;
        std::uint32_t actionSequence = 0;

        bool operator==(const CancelActionRequest&) const = default;
    };

    using GameplayRequest = std::variant<
        WalkRequest, ChopRequest, TakeRequest, DropRequest, CancelActionRequest>;

    enum class OutcomeCode : std::uint8_t
    {
        Accepted = 0,
        Completed = 1,
        AlreadyActive = 2,
        Duplicate = 3,
        InvalidSequence = 4,
        UnknownPlayer = 5,
        InvalidWalk = 6,
        StaleTarget = 7,
        TargetUnavailable = 8,
        WrongPlane = 9,
        NoRoute = 10,
        InterruptedRoute = 11,
        TreeLevelRequired = 12,
        AxeRequired = 13,
        AxeLevelRequired = 14,
        InventoryFull = 15,
        Cancelled = 16,
        Replaced = 17,
        InvalidTarget = 18,
        StaleInventory = 19,
        InvalidSlot = 20,
        InvalidQuantity = 21,
        GroundCapacity = 22
    };

    struct CommandReceipt
    {
        std::uint32_t tick = 0;
        std::uint32_t sequence = 0;
        OutcomeCode outcome = OutcomeCode::Accepted;
        std::uint32_t actionSequence = 0;

        bool operator==(const CommandReceipt&) const = default;
    };

    struct ActionOutcome
    {
        std::uint32_t tick = 0;
        std::uint32_t actionSequence = 0;
        OutcomeCode outcome = OutcomeCode::Completed;

        bool operator==(const ActionOutcome&) const = default;
    };

    using GameplayEvent = std::variant<CommandReceipt, ActionOutcome>;

    std::uint32_t commandSequence(const GameplayRequest& request);
    void setCommandSequence(GameplayRequest& request, std::uint32_t sequence);

    std::vector<std::uint8_t> encode(const ContentHello& packet);
    std::vector<std::uint8_t> encode(const ChopRequest& packet);
    std::vector<std::uint8_t> encode(const TakeRequest& packet);
    std::vector<std::uint8_t> encode(const DropRequest& packet);
    std::vector<std::uint8_t> encode(const CancelActionRequest& packet);
    std::vector<std::uint8_t> encode(const CommandReceipt& packet);
    std::vector<std::uint8_t> encode(const ActionOutcome& packet);
    std::vector<std::uint8_t> encode(const GameplayRequest& request);

    ContentHello decodeContentHello(const Packet& packet);
    ChopRequest decodeChopRequest(const Packet& packet);
    TakeRequest decodeTakeRequest(const Packet& packet);
    DropRequest decodeDropRequest(const Packet& packet);
    CancelActionRequest decodeCancelActionRequest(const Packet& packet);
    CommandReceipt decodeCommandReceipt(const Packet& packet);
    ActionOutcome decodeActionOutcome(const Packet& packet);
    GameplayRequest decodeGameplayRequest(const Packet& packet);
}
