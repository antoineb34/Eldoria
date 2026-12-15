#include "GameWorld.h"

namespace eld::game
{
    OutcomeCode GameWorld::equip(PlayerId id, Player& player, const EquipCommand& command,
                                 Outcomes& outcomes)
    {
        if (command.inventoryRevision != player.inventory.revision()) {
            return OutcomeCode::StaleInventory;
        }
        if (command.equipmentRevision != player.equipment.revision()) {
            return OutcomeCode::StaleEquipment;
        }
        const auto& slots = player.inventory.slots();
        if (command.slot >= slots.size() || !slots[command.slot]) {
            return OutcomeCode::InvalidSlot;
        }
        const auto* definition = content_.findEquipment(slots[command.slot]->item);
        if (!definition) {
            return OutcomeCode::NotEquippable;
        }
        if (player.skills.level(Skill::Attack) < definition->requiredAttack) {
            return OutcomeCode::EquipmentLevelRequired;
        }

        auto staged = player.inventory;
        const auto incoming = staged.remove(command.slot, 1);
        const auto& outgoing = player.equipment.weapon();
        if (outgoing && !staged.add(*content_.findItem(outgoing->item), outgoing->quantity)) {
            return OutcomeCode::InventoryFull;
        }
        player.inventory = staged;
        player.equipment.setWeapon(incoming);
        finishInteraction(id, player, OutcomeCode::Replaced, outcomes);
        return OutcomeCode::Completed;
    }

    OutcomeCode GameWorld::unequip(PlayerId id, Player& player, const UnequipCommand& command,
                                   Outcomes& outcomes)
    {
        if (command.inventoryRevision != player.inventory.revision()) {
            return OutcomeCode::StaleInventory;
        }
        if (command.equipmentRevision != player.equipment.revision()) {
            return OutcomeCode::StaleEquipment;
        }
        const auto& outgoing = player.equipment.weapon();
        if (command.slot != EquipmentSlot::Weapon || !outgoing) {
            return OutcomeCode::InvalidSlot;
        }
        if (!player.inventory.add(*content_.findItem(outgoing->item), outgoing->quantity)) {
            return OutcomeCode::InventoryFull;
        }
        player.equipment.setWeapon(std::nullopt);
        finishInteraction(id, player, OutcomeCode::Replaced, outcomes);
        return OutcomeCode::Completed;
    }
}
