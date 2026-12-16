#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <variant>
#include <vector>

namespace eld::location { struct LocationDefinition; }
namespace eld::npc { struct NpcDefinition; }

namespace eld::client {

struct InventoryStack {
    // The adapter resolves the gameplay item through the active content bindings.
    std::optional<std::uint16_t> cacheItemId;
    std::uint32_t quantity;
    bool canWield = false;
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

struct FiremakingItems {
    std::uint16_t ignition;
    std::uint16_t fuel;
};

struct ConfirmedSkillingView {
    ConfirmedSkillView mining;
    ConfirmedSkillView firemaking;
    std::optional<FiremakingItems> firemakingItems;
};

struct ConfirmedPlayerView {
    std::uint64_t inventoryRevision = 0;
    std::array<std::optional<InventoryStack>, 28> inventory;
    std::uint8_t woodcuttingLevel = 1;
    std::uint32_t woodcuttingXpTenths = 0;
    std::optional<std::uint32_t> activeInteraction;
    std::optional<ConfirmedCombatView> combat;
    // Present only in a negotiated session with the skilling adapter.
    std::optional<ConfirmedSkillingView> skilling;
};

struct ObjectRef {
    std::uint32_t id;
    std::uint64_t revision;
};

struct LocationTarget {
    ObjectRef object;
    std::optional<std::uint16_t> cacheDefinitionId;
    bool canChop;
    std::shared_ptr<const eld::location::LocationDefinition> definition;
};

struct PileTarget {
    std::uint32_t id;
    std::optional<std::uint16_t> cacheItemId;
};

struct NpcRef {
    std::uint32_t id;
    std::uint32_t generation;
};

struct NpcTarget {
    NpcRef npc;
    std::uint16_t cacheDefinitionId;
    std::shared_ptr<const eld::npc::NpcDefinition> definition;
};

struct RockTarget {
    ObjectRef object;
    std::uint16_t cacheDefinitionId;
    bool ready;
    std::shared_ptr<const eld::location::LocationDefinition> definition;
};

using WorldTarget = std::variant<LocationTarget, PileTarget, NpcTarget, RockTarget>;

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

struct EquipIntent {
    std::uint8_t slot;
    std::uint64_t inventoryRevision;
    std::uint64_t equipmentRevision;
};

struct UnequipIntent {
    EquipmentSlot slot;
    std::uint64_t inventoryRevision;
    std::uint64_t equipmentRevision;
};

struct AttackIntent {
    NpcRef npc;
};

struct MineIntent {
    ObjectRef rock;
};

struct LightLogIntent {
    std::uint8_t tinderboxSlot;
    std::uint8_t logSlot;
    std::uint64_t inventoryRevision;
};

// The session assigns request sequences and handles encoding.
using GameplayIntent = std::variant<ChopIntent, TakeIntent, DropIntent, CancelIntent,
                                    EquipIntent, UnequipIntent, AttackIntent, MineIntent, LightLogIntent>;

enum class GameplayOutcome {
    Accepted, Completed, AlreadyActive, Duplicate, InvalidSequence, UnknownPlayer,
    InvalidWalk, StaleTarget, TargetUnavailable, WrongPlane, NoRoute, InterruptedRoute,
    TreeLevelRequired, AxeRequired, AxeLevelRequired, InventoryFull, StaleInventory,
    InvalidSlot, InvalidQuantity, GroundCapacity, Cancelled, Replaced,
    StaleEquipment, NotEquippable, EquipmentLevelRequired, WeaponRequired, ActorDead,
    InterruptedByCombat,
    MiningLevelRequired, PickaxeRequired, PickaxeLevelRequired, FiremakingLevelRequired,
    InvalidFiremakingItems, FiremakingTileUnavailable, FireCapacity,
    MiningAccepted, FiremakingAccepted,
};

inline bool isSkillingIntent(const GameplayIntent& intent) {
    return std::holds_alternative<MineIntent>(intent) || std::holds_alternative<LightLogIntent>(intent);
}

struct CombatFeedback {
    enum class Kind {
        Hit, Miss, Damaged, Avoided, DefeatedNpc, PlayerDefeated, PlayerRespawned
    };
    Kind kind;
    std::optional<std::uint16_t> npcDefinition;
    std::uint16_t damage = 0;
};

struct DamageTarget {
    enum class Kind { Player, Npc };
    Kind kind;
    std::uint32_t id;
    std::uint32_t generation;
    bool operator==(const DamageTarget&) const = default;
};

struct ConfirmedDamage {
    std::uint64_t serial;
    DamageTarget target;
    std::uint16_t appliedDamage;
};

struct ConfirmedGameplayUpdate {
    std::uint32_t tick;
    ConfirmedPlayerView player;
    std::vector<GameplayOutcome> outcomes;
    std::vector<CombatFeedback> combatFeedback;
    std::vector<ConfirmedDamage> damage;
    // Entire viewer-visible Copper rock set for this complete tick.
    std::vector<RockTarget> copperRocks;
};

// Receipts and outcomes describe commands. Only the complete owner snapshot changes active state.
inline bool acceptGameplayState(const ConfirmedGameplayUpdate& update,
                                std::optional<std::uint32_t>& lastTick,
                                std::optional<ConfirmedPlayerView>& player,
                                std::vector<RockTarget>& copperRocks) {
    if (lastTick && update.tick <= *lastTick) {
        return false;
    }
    lastTick = update.tick;
    player = update.player;
    copperRocks = update.copperRocks;
    return true;
}

} // namespace eld::client
