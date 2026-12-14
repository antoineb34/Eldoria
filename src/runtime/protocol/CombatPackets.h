#pragma once

#include <array>
#include <optional>
#include <variant>

#include "GameplayStatePackets.h"

namespace eld::protocol
{
    inline constexpr std::size_t EquipmentSlotCount = static_cast<std::size_t>(EquipmentSlot::Ammunition) + 1;

    struct HealthState
    {
        std::uint16_t current = 0;
        std::uint16_t maximum = 0;

        bool operator==(const HealthState&) const = default;
    };

    struct CombatSkillState
    {
        std::uint32_t experience = 0;
        std::uint8_t level = 1;

        bool operator==(const CombatSkillState&) const = default;
    };

    struct CombatOwner
    {
        std::uint32_t playerId = 0;
        std::uint64_t equipmentRevision = 0;
        std::array<std::optional<ItemStackState>, EquipmentSlotCount> equipment;
        HealthState health;
        CombatSkillState attack;
        CombatSkillState strength;
        CombatSkillState defence;
        CombatSkillState hitpoints;

        bool operator==(const CombatOwner&) const = default;
    };

    struct CombatOwnerState
    {
        std::uint32_t tick = 0;
        std::optional<CombatOwner> owner;
    };

    enum class LifePhase : std::uint8_t { Alive, Dying, WaitingRespawn };

    struct CombatPlayerState
    {
        std::uint32_t playerId = 0;
        std::uint32_t generation = 0;
        std::uint32_t weaponItemId = 0;
        HealthState health;
        LifePhase phase = LifePhase::Alive;

        bool operator==(const CombatPlayerState&) const = default;
    };

    struct NpcState
    {
        NpcRef ref;
        std::uint32_t definitionId = 0;
        Tile tile;
        Facing facing = Facing::South;
        std::uint8_t size = 1;
        HealthState health;
        LifePhase phase = LifePhase::Alive;

        bool operator==(const NpcState&) const = default;
    };

    struct VisibleCombatPlayers
    {
        std::uint32_t tick = 0;
        std::uint16_t pageIndex = 0;
        std::uint16_t pageCount = 1;
        std::vector<CombatPlayerState> entries;
    };

    struct VisibleNpcs
    {
        std::uint32_t tick = 0;
        std::uint16_t pageIndex = 0;
        std::uint16_t pageCount = 1;
        std::vector<NpcState> entries;
    };

    enum class CombatActorKind : std::uint8_t { Player, Npc };

    struct CombatActorRef
    {
        CombatActorKind kind = CombatActorKind::Player;
        std::uint32_t id = 0;
        std::uint32_t generation = 0;

        bool operator==(const CombatActorRef&) const = default;
    };

    struct MeleeSwing
    {
        std::uint32_t tick = 0;
        std::uint64_t serial = 0;
        CombatActorRef attacker;
        CombatActorRef target;
        std::uint32_t weaponItemId = 0;
        bool accurate = false;
        std::uint16_t appliedDamage = 0;
        std::uint16_t targetHealthAfter = 0;

        bool operator==(const MeleeSwing&) const = default;
    };

    struct LifeChanged
    {
        std::uint32_t tick = 0;
        CombatActorRef actor;
        LifePhase phase = LifePhase::Alive;
        Tile tile;

        bool operator==(const LifeChanged&) const = default;
    };

    using CombatEvent = std::variant<MeleeSwing, LifeChanged>;

    struct CombatEvents
    {
        std::uint32_t tick = 0;
        std::uint16_t pageIndex = 0;
        std::uint16_t pageCount = 1;
        std::vector<CombatEvent> entries;
    };

    constexpr std::size_t encodedSize(const CombatPlayerState&) noexcept { return 17; }
    constexpr std::size_t encodedSize(const NpcState&) noexcept { return 24; }
    std::size_t encodedSize(const CombatEvent& event) noexcept;

    std::vector<std::uint8_t> encode(const CombatOwnerState& state);
    std::vector<std::uint8_t> encode(const VisibleCombatPlayers& state);
    std::vector<std::uint8_t> encode(const VisibleNpcs& state);
    std::vector<std::uint8_t> encode(const CombatEvents& state);

    CombatOwnerState decodeCombatOwnerState(const Packet& packet);
    VisibleCombatPlayers decodeVisibleCombatPlayers(const Packet& packet);
    VisibleNpcs decodeVisibleNpcs(const Packet& packet);
    CombatEvents decodeCombatEvents(const Packet& packet);
}
