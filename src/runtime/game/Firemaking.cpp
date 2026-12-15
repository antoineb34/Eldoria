#include "GameWorld.h"

#include <algorithm>

namespace eld::game
{
    OutcomeCode GameWorld::startLightLog(PlayerId id, Player& player, const LightLogCommand& command,
                                         Outcomes& outcomes)
    {
        const auto tile = player.position;
        const auto& settings = content_.firemaking;
        const LightLogAction action{settings ? settings->tinderbox : ItemId{}, command.tinderboxSlot,
                                    command.logSlot, command.inventoryRevision, tick_,
                                    std::uint64_t{tick_} + (settings ? settings->ignitionTicks : 0)};
        const auto code = canLightLog(player, tile, action);
        if (code == OutcomeCode::Accepted && player.interaction &&
            player.interaction->target == InteractionTarget{tile}) {
            const auto& current = std::get<LightLogAction>(player.interaction->action);
            if (current.tinderboxSlot == action.tinderboxSlot && current.logSlot == action.logSlot &&
                current.inventoryRevision == action.inventoryRevision) {
                return OutcomeCode::AlreadyActive;
            }
        }

        finishInteraction(id, player, OutcomeCode::Replaced, outcomes);
        if (code != OutcomeCode::Accepted) {
            return code;
        }

        if (player.stepsTaken < player.route.size()) {
            player.route.clear();
            player.outcome = WalkOutcome::Interrupted;
        }
        player.interaction = Interaction{command.sequence, nextInteractionOrder_++, tile, action};
        return OutcomeCode::Accepted;
    }

    OutcomeCode GameWorld::canLightLog(const Player& player, const world::TilePosition& tile,
                                       const LightLogAction& action) const
    {
        const auto& settings = content_.firemaking;
        if (!settings || std::ranges::find(settings->allowedTiles, tile) == settings->allowedTiles.end() || !walkable(tile)) {
            return OutcomeCode::FiremakingTileUnavailable;
        }
        if (player.position != tile) {
            return OutcomeCode::InterruptedRoute;
        }
        if (action.inventoryRevision != player.inventory.revision()) {
            return OutcomeCode::StaleInventory;
        }
        const auto& slots = player.inventory.slots();
        if (action.tinderboxSlot >= slots.size() || action.logSlot >= slots.size() ||
            !slots[action.tinderboxSlot] || !slots[action.logSlot]) {
            return OutcomeCode::InvalidSlot;
        }
        if (slots[action.tinderboxSlot]->item != settings->tinderbox ||
            slots[action.logSlot]->item != settings->logs) {
            return OutcomeCode::InvalidFiremakingItems;
        }
        if (player.skills.level(Skill::Firemaking) < settings->requiredLevel) {
            return OutcomeCode::FiremakingLevelRequired;
        }
        if (std::ranges::any_of(activeFires_, [&tile](const auto& entry) {
            return entry.second.tile == tile;
        })) {
            return OutcomeCode::TargetUnavailable;
        }
        if (nextFireId_ == 0 || activeFires_.size() + pendingAshes_.size() >= settings->maxFires) {
            return OutcomeCode::FireCapacity;
        }
        return OutcomeCode::Accepted;
    }

    void GameWorld::advanceLightLog(PlayerId id, Player& player, Outcomes& outcomes)
    {
        const auto& interaction = *player.interaction;
        const auto tile = std::get<world::TilePosition>(interaction.target);
        const auto& action = std::get<LightLogAction>(interaction.action);
        const auto code = canLightLog(player, tile, action);
        if (code != OutcomeCode::Accepted) {
            finishInteraction(id, player, code, outcomes);
            return;
        }
        if (action.ignitionTick > tick_) {
            return;
        }

        auto stagedInventory = player.inventory;
        if (!stagedInventory.remove(action.logSlot, 1)) {
            finishInteraction(id, player, OutcomeCode::InvalidSlot, outcomes);
            return;
        }

        const auto& settings = *content_.firemaking;
        const auto fire = static_cast<FireId>(nextFireId_);
        activeFires_.emplace(fire, ActiveFire{fire, tile, tick_, std::uint64_t{tick_} + settings.lifetimeTicks});
        ++nextFireId_;

        // The site and inventory have both been validated and the fire is allocated.
        player.inventory = stagedInventory;
        player.skills.addExperience(Skill::Firemaking, settings.experience);
        finishInteraction(id, player, OutcomeCode::Completed, outcomes);
        finishTargetInteractions(tile, outcomes);
        tryStepPlayer(player, {tile.x - 1, tile.y, tile.plane});
    }

    void GameWorld::advanceFireLifecycle()
    {
        if (!content_.firemaking) {
            return;
        }
        const ItemStack ashes{content_.firemaking->ashes, 1};
        std::erase_if(pendingAshes_, [&](const auto& entry) {
            return placeGroundItem(ashes, entry.second);
        });
        std::erase_if(activeFires_, [&](const auto& entry) {
            const auto& fire = entry.second;
            if (fire.expiryTick > tick_) {
                return false;
            }
            if (!placeGroundItem(ashes, fire.tile)) {
                pendingAshes_.emplace(fire.id, fire.tile);
            }
            return true;
        });
    }
}
