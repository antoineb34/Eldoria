#include "GameplayInterfaceAdapter.h"

#include "../OakwatchMelee.h"
#include "../OakwatchWoodcutting.h"

#include <algorithm>

#include <stdexcept>
#include <tuple>
#include <type_traits>

namespace eld::client
{
    namespace
    {
        GameplayOutcome toInterface(protocol::OutcomeCode code)
        {
            using Wire = protocol::OutcomeCode;
            using Ui = GameplayOutcome;
            switch (code) {
                case Wire::Accepted: return Ui::Accepted;
                case Wire::Completed: return Ui::Completed;
                case Wire::AlreadyActive: return Ui::AlreadyActive;
                case Wire::Duplicate: return Ui::Duplicate;
                case Wire::InvalidSequence: return Ui::InvalidSequence;
                case Wire::UnknownPlayer: return Ui::UnknownPlayer;
                case Wire::InvalidWalk: return Ui::InvalidWalk;
                case Wire::StaleTarget: return Ui::StaleTarget;
                case Wire::TargetUnavailable: return Ui::TargetUnavailable;
                case Wire::WrongPlane: return Ui::WrongPlane;
                case Wire::NoRoute: return Ui::NoRoute;
                case Wire::InterruptedRoute: return Ui::InterruptedRoute;
                case Wire::TreeLevelRequired: return Ui::TreeLevelRequired;
                case Wire::AxeRequired: return Ui::AxeRequired;
                case Wire::AxeLevelRequired: return Ui::AxeLevelRequired;
                case Wire::InventoryFull: return Ui::InventoryFull;
                case Wire::StaleInventory: return Ui::StaleInventory;
                case Wire::InvalidSlot: return Ui::InvalidSlot;
                case Wire::InvalidQuantity: return Ui::InvalidQuantity;
                case Wire::GroundCapacity: return Ui::GroundCapacity;
                case Wire::Cancelled: return Ui::Cancelled;
                case Wire::Replaced: return Ui::Replaced;
                case Wire::StaleEquipment: return Ui::StaleEquipment;
                case Wire::NotEquippable: return Ui::NotEquippable;
                case Wire::EquipmentLevelRequired: return Ui::EquipmentLevelRequired;
                case Wire::WeaponRequired: return Ui::WeaponRequired;
                case Wire::ActorDead: return Ui::ActorDead;
                case Wire::InterruptedByCombat: return Ui::InterruptedByCombat;
            }
            throw std::logic_error("Unknown gameplay presentation outcome");
        }
    }

    bool hasMeleeContent(std::uint32_t compatibilityId)
    {
        return compatibilityId == app::oakwatch::melee::CompatibilityId;
    }

    std::optional<std::uint16_t> nativeGameplayItem(std::uint32_t itemId, bool melee)
    {
        if (melee) {
            switch (itemId) {
                case app::oakwatch::melee::BronzeSword: return app::oakwatch::melee::NativeBronzeSword;
                case app::oakwatch::melee::Bones: return app::oakwatch::melee::NativeBones;
            }
        }
        return app::oakwatch::nativeItem(itemId);
    }

    std::optional<std::uint16_t> nativeNpc(std::uint32_t definitionId)
    {
        if (definitionId == app::oakwatch::melee::Goblin) {
            return app::oakwatch::melee::NativeGoblin;
        }
        return std::nullopt;
    }

    protocol::GameplayRequest toGameplayRequest(const GameplayIntent& intent)
    {
        return std::visit([](const auto& input) -> protocol::GameplayRequest {
            using Input = std::decay_t<decltype(input)>;
            if constexpr (std::is_same_v<Input, ChopIntent>) {
                return protocol::ChopRequest{0, {input.object.id, input.object.revision}};
            } else if constexpr (std::is_same_v<Input, TakeIntent>) {
                return protocol::TakeRequest{0, input.pileId};
            } else if constexpr (std::is_same_v<Input, DropIntent>) {
                return protocol::DropRequest{0, input.slot, input.inventoryRevision, input.quantity};
            } else if constexpr (std::is_same_v<Input, CancelIntent>) {
                return protocol::CancelActionRequest{0, input.initiatingSequence};
            } else if constexpr (std::is_same_v<Input, EquipIntent>) {
                return protocol::EquipRequest{0, input.slot, input.inventoryRevision, input.equipmentRevision};
            } else if constexpr (std::is_same_v<Input, UnequipIntent>) {
                static_assert(static_cast<std::uint8_t>(EquipmentSlot::Weapon) ==
                              static_cast<std::uint8_t>(protocol::EquipmentSlot::Weapon));
                return protocol::UnequipRequest{0, static_cast<protocol::EquipmentSlot>(input.slot),
                                               input.inventoryRevision, input.equipmentRevision};
            } else {
                static_assert(std::is_same_v<Input, AttackIntent>);
                return protocol::AttackNpcRequest{0, {input.npc.id, input.npc.generation}};
            }
        }, intent);
    }

    ConfirmedGameplayUpdate toGameplayUpdate(
        const protocol::GameplayTick& tick,
        bool melee)
    {
        ConfirmedGameplayUpdate update;
        update.tick = tick.owner.tick;
        update.player.inventoryRevision = tick.owner.inventoryRevision;
        update.player.woodcuttingXpTenths = tick.owner.woodcuttingExperience;
        update.player.woodcuttingLevel = tick.owner.woodcuttingLevel;
        if (tick.owner.action.phase != protocol::ActionPhase::Idle) {
            update.player.activeInteraction = tick.owner.action.sequence;
        }
        static_assert(protocol::InventorySlots == std::tuple_size_v<decltype(update.player.inventory)>);
        for (std::size_t index = 0; index < protocol::InventorySlots; ++index) {
            if (const auto& slot = tick.owner.inventory[index]) {
                update.player.inventory[index] = InventoryStack{
                    nativeGameplayItem(slot->itemId, melee), slot->quantity,
                    melee && tick.combat && slot->itemId == app::oakwatch::melee::BronzeSword};
            }
        }
        for (const auto& event : tick.events) {
            update.outcomes.push_back(std::visit(
                [](const auto& outcome) { return toInterface(outcome.outcome); }, event));
        }
        if (!melee || !tick.combat) {
            return update;
        }

        const auto& combat = *tick.combat;
        const auto& owner = combat.owner;
        auto& view = update.player.combat.emplace();
        view.equipmentRevision = owner.equipmentRevision;
        view.currentHealth = owner.health.current;
        view.maximumHealth = owner.health.maximum;
        view.attack = {owner.attack.level, owner.attack.experience};
        view.strength = {owner.strength.level, owner.strength.experience};
        view.defence = {owner.defence.level, owner.defence.experience};
        view.hitpoints = {owner.hitpoints.level, owner.hitpoints.experience};
        static_assert(protocol::EquipmentSlotCount == std::tuple_size_v<decltype(view.equipment)>);
        for (std::size_t index = 0; index < owner.equipment.size(); ++index) {
            if (const auto& slot = owner.equipment[index]) {
                view.equipment[index] = InventoryStack{nativeGameplayItem(slot->itemId, melee), slot->quantity};
            }
        }

        using Kind = CombatFeedback::Kind;
        const auto isLocal = [&owner](const protocol::CombatActorRef& actor) {
            return actor.kind == protocol::CombatActorKind::Player && actor.id == owner.playerId;
        };
        const auto npcDefinition = [&combat](const protocol::CombatActorRef& actor) {
            const auto npc = std::ranges::find_if(combat.npcs, [&actor](const auto& npc) {
                return npc.ref.id == actor.id && npc.ref.generation == actor.generation;
            });
            return npc == combat.npcs.end() ? std::nullopt : nativeNpc(npc->definitionId);
        };
        for (const auto& event : tick.combatEvents) {
            if (const auto* swing = std::get_if<protocol::MeleeSwing>(&event)) {
                if (swing->accurate && swing->appliedDamage > 0) {
                    const auto& target = swing->target;
                    const auto kind = target.kind == protocol::CombatActorKind::Player
                        ? DamageTarget::Kind::Player : DamageTarget::Kind::Npc;
                    update.damage.push_back({swing->serial, {kind, target.id, target.generation},
                                             swing->appliedDamage});
                }
                if (isLocal(swing->attacker)) {
                    const auto npc = npcDefinition(swing->target);
                    update.combatFeedback.push_back(
                        {swing->accurate ? Kind::Hit : Kind::Miss, npc, swing->appliedDamage});
                    if (swing->appliedDamage > 0 && swing->targetHealthAfter == 0) {
                        update.combatFeedback.push_back({Kind::DefeatedNpc, npc});
                    }
                } else if (isLocal(swing->target)) {
                    update.combatFeedback.push_back({swing->accurate ? Kind::Damaged : Kind::Avoided,
                                                     npcDefinition(swing->attacker), swing->appliedDamage});
                }
            } else if (const auto* life = std::get_if<protocol::LifeChanged>(&event);
                       life && isLocal(life->actor)) {
                if (life->phase == protocol::LifePhase::Dying) {
                    update.combatFeedback.push_back({Kind::PlayerDefeated, std::nullopt});
                } else if (life->phase == protocol::LifePhase::Alive) {
                    update.combatFeedback.push_back({Kind::PlayerRespawned, std::nullopt});
                }
            }
        }
        return update;
    }
}
