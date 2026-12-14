#include "GameplayInterfaceAdapter.h"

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
            } else {
                static_assert(std::is_same_v<Input, CancelIntent>);
                return protocol::CancelActionRequest{0, input.initiatingSequence};
            }
        }, intent);
    }

    ConfirmedGameplayUpdate toGameplayUpdate(
        const protocol::GameplayTick& tick,
        const std::function<std::optional<std::uint16_t>(std::uint32_t)>& resolveItem)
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
                    resolveItem(slot->itemId), slot->quantity};
            }
        }
        for (const auto& event : tick.events) {
            update.outcomes.push_back(std::visit(
                [](const auto& outcome) { return toInterface(outcome.outcome); }, event));
        }
        return update;
    }
}
