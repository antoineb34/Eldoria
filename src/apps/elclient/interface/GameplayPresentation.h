#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <variant>
#include <vector>

namespace eld::client {

struct InventoryStack {
    // The adapter resolves the gameplay item through the active content bindings.
    std::optional<std::uint16_t> cacheItemId;
    std::uint32_t quantity;
};

enum class EquipmentSlot : std::uint8_t {
    Head, Cape, Neck, Weapon, Torso, Shield, Legs, Hands, Feet, Ring, Ammunition, Count
};

struct ConfirmedSkillView {
    std::uint8_t level = 1;
    std::uint32_t xpTenths = 0;
};

struct ConfirmedCombatView {
    std::uint64_t equipmentRevision = 0;
    std::array<std::optional<InventoryStack>, static_cast<std::size_t>(EquipmentSlot::Count)> equipment;
    std::uint16_t currentHealth = 0;
    std::uint16_t maximumHealth = 0;
    ConfirmedSkillView attack;
    ConfirmedSkillView strength;
    ConfirmedSkillView defence;
    ConfirmedSkillView hitpoints;
};

struct ConfirmedPlayerView {
    std::uint64_t inventoryRevision = 0;
    std::array<std::optional<InventoryStack>, 28> inventory;
    std::uint8_t woodcuttingLevel = 1;
    std::uint32_t woodcuttingXpTenths = 0;
    std::optional<std::uint32_t> activeInteraction;
    std::optional<ConfirmedCombatView> combat;
};

struct ObjectRef {
    std::uint32_t id;
    std::uint64_t revision;
};

struct LocationTarget {
    ObjectRef object;
    std::optional<std::uint16_t> cacheDefinitionId;
    bool canChop;
};

struct PileTarget {
    std::uint32_t id;
    std::optional<std::uint16_t> cacheItemId;
};

using WorldTarget = std::variant<LocationTarget, PileTarget>;

struct ChopIntent {
    ObjectRef object;
};

struct TakeIntent {
    std::uint32_t pileId;
};

struct DropIntent {
    std::uint8_t slot;
    std::uint64_t inventoryRevision;
    std::uint32_t quantity;
};

struct CancelIntent {
    std::uint32_t initiatingSequence;
};

// The session assigns request sequences and handles encoding.
using GameplayIntent = std::variant<ChopIntent, TakeIntent, DropIntent, CancelIntent>;

enum class GameplayOutcome {
    Accepted, Completed, AlreadyActive, Duplicate, InvalidSequence, UnknownPlayer,
    InvalidWalk, StaleTarget, TargetUnavailable, WrongPlane, NoRoute, InterruptedRoute,
    TreeLevelRequired, AxeRequired, AxeLevelRequired, InventoryFull, StaleInventory,
    InvalidSlot, InvalidQuantity, GroundCapacity, Cancelled, Replaced,
    StaleEquipment, NotEquippable, EquipmentLevelRequired, WeaponRequired, ActorDead,
    InterruptedByCombat,
};

struct ConfirmedGameplayUpdate {
    std::uint32_t tick;
    ConfirmedPlayerView player;
    std::vector<GameplayOutcome> outcomes;
};

} // namespace eld::client
