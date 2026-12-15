#include "GameWorld.h"

#include <utility>

namespace eld::game
{
    std::vector<GroundItemView> GameWorld::visibleGroundItems(PlayerId viewer) const
    {
        const auto player = players_.find(viewer);
        if (player == players_.end()) {
            return {};
        }
        std::vector<GroundItemView> visible;
        for (const auto& [id, item] : groundItems_) {
            if (item.view.tile.plane == player->second.position.plane && item.visibleTo(viewer, tick_)) {
                visible.push_back(item.view);
            }
        }
        return visible;
    }

    OutcomeCode GameWorld::drop(PlayerId id, Player& player, const DropCommand& command,
                                Outcomes& outcomes)
    {
        if (command.inventoryRevision != player.inventory.revision()) {
            return OutcomeCode::StaleInventory;
        }
        const auto& slots = player.inventory.slots();
        if (command.slot >= slots.size() || !slots[command.slot]) {
            return OutcomeCode::InvalidSlot;
        }

        auto stagedInventory = player.inventory;
        const auto stack = stagedInventory.remove(command.slot, command.quantity);
        if (!stack) {
            return OutcomeCode::InvalidQuantity;
        }
        // Allocate the pile before committing the inventory removal.
        if (!placeGroundItem(*stack, player.position, id)) {
            return OutcomeCode::GroundCapacity;
        }
        player.inventory = stagedInventory;

        if (player.interaction) {
            if (const auto* ref = std::get_if<ObjectRef>(&player.interaction->target)) {
                const auto code = std::holds_alternative<TreeId>(objects_.at(ref->id).definition)
                    ? canChop(player, *ref).code : canMine(player, *ref).code;
                if (code != OutcomeCode::Accepted) {
                    finishInteraction(id, player, code, outcomes);
                }
            }
        }
        return OutcomeCode::Completed;
    }

    bool GameWorld::placeGroundItem(ItemStack stack, const world::TilePosition& tile,
                                    std::optional<PlayerId> owner)
    {
        const auto& settings = content_.groundItems;
        if (nextGroundItemId_ == 0 || groundItems_.size() >= settings.maxPiles) {
            return false;
        }
        const auto id = static_cast<GroundItemId>(nextGroundItemId_);
        const auto publicTick = std::uint64_t{tick_} + (owner ? settings.privateTicks : 0);
        groundItems_.emplace(id, GroundItem{{id, stack, tile}, owner.value_or(0),
            publicTick, std::uint64_t{tick_} + settings.lifetimeTicks});
        ++nextGroundItemId_;
        return true;
    }

    OutcomeCode GameWorld::startTake(PlayerId id, Player& player, const TakeCommand& command,
                                     Outcomes& outcomes)
    {
        const auto* item = findGroundItem(command.target);
        const auto eligibility = canTake(id, player, item);
        if (player.interaction && player.interaction->target == InteractionTarget{command.target} &&
            eligibility == OutcomeCode::Accepted) {
            return OutcomeCode::AlreadyActive;
        }
        finishInteraction(id, player, OutcomeCode::Replaced, outcomes);
        if (eligibility != OutcomeCode::Accepted) {
            return eligibility;
        }

        Approach approach;
        if (player.position != item->view.tile) {
            auto path = findApproachPath(player.position, item->view.tile);
            if (!path) {
                return OutcomeCode::NoRoute;
            }
            approach.route = std::move(path->tiles);
        }
        startApproach(player, command.sequence, command.target, std::move(approach));
        return OutcomeCode::Accepted;
    }

    const GroundItem* GameWorld::findGroundItem(GroundItemId id) const
    {
        const auto item = groundItems_.find(id);
        return item == groundItems_.end() ? nullptr : &item->second;
    }

    OutcomeCode GameWorld::canTake(PlayerId id, const Player& player, const GroundItem* item) const
    {
        if (!item || !item->visibleTo(id, tick_)) {
            return OutcomeCode::TargetUnavailable;
        }
        if (player.position.plane != item->view.tile.plane) {
            return OutcomeCode::WrongPlane;
        }
        const auto stack = item->view.stack;
        return player.inventory.canAdd(*content_.findItem(stack.item), stack.quantity)
            ? OutcomeCode::Accepted : OutcomeCode::InventoryFull;
    }

    void GameWorld::advanceTake(PlayerId id, Player& player, Outcomes& outcomes)
    {
        const auto& interaction = *player.interaction;
        const auto target = std::get<GroundItemId>(interaction.target);
        const auto& approach = std::get<Approach>(interaction.action);
        if (approach.stepsTaken < approach.route.size()) {
            return;
        }
        const auto* item = findGroundItem(target);
        const auto code = canTake(id, player, item);
        if (code != OutcomeCode::Accepted) {
            finishInteraction(id, player, code, outcomes);
            return;
        }
        if (player.position != item->view.tile) {
            finishInteraction(id, player, OutcomeCode::InterruptedRoute, outcomes);
            return;
        }
        const auto stack = item->view.stack;
        if (!player.inventory.add(*content_.findItem(stack.item), stack.quantity)) {
            finishInteraction(id, player, OutcomeCode::InventoryFull, outcomes);
            return;
        }
        groundItems_.erase(target);
        finishInteraction(id, player, OutcomeCode::Completed, outcomes);
        finishTargetInteractions(target, outcomes);
    }

    void GameWorld::expireGroundItems(Outcomes& outcomes)
    {
        const auto expired = std::erase_if(groundItems_, [this](const auto& entry) {
            return entry.second.expiryTick <= tick_;
        });
        if (expired == 0) {
            return;
        }
        for (auto& [id, player] : players_) {
            if (player.interaction) {
                const auto* pile = std::get_if<GroundItemId>(&player.interaction->target);
                if (pile && !groundItems_.contains(*pile)) {
                    finishInteraction(id, player, OutcomeCode::TargetUnavailable, outcomes);
                }
            }
        }
    }
}
