#include "GameWorld.h"

#include <algorithm>
#include <utility>

namespace eld::game
{
    OutcomeCode GameWorld::startChop(PlayerId id, Player& player, const ChopCommand& command,
                                     Outcomes& outcomes)
    {
        const auto eligibility = canChop(player, command.target);
        if (player.interaction && player.interaction->target == InteractionTarget{command.target} &&
            eligibility.code == OutcomeCode::Accepted) {
            return OutcomeCode::AlreadyActive;
        }

        finishInteraction(id, player, OutcomeCode::Replaced, outcomes);
        if (eligibility.code != OutcomeCode::Accepted) {
            return eligibility.code;
        }

        auto approach = planObjectApproach(player, objects_.at(command.target.id));
        if (!approach) {
            return OutcomeCode::NoRoute;
        }

        startApproach(player, command.sequence, command.target, std::move(*approach));
        return OutcomeCode::Accepted;
    }

    GameWorld::ChopEligibility GameWorld::canChop(const Player& player, ObjectRef target) const
    {
        const auto object = objects_.find(target.id);
        if (object == objects_.end() || object->second.ref != target) {
            return {OutcomeCode::StaleTarget};
        }
        const auto* definition = std::get_if<TreeId>(&object->second.definition);
        if (!definition || !object->second.ready()) {
            return {OutcomeCode::TargetUnavailable};
        }
        if (player.position.plane != object->second.placement.anchor.plane) {
            return {OutcomeCode::WrongPlane};
        }
        const auto& tree = *content_.findTree(*definition);
        const auto level = player.skills.woodcuttingLevel();
        if (level < tree.requiredLevel) {
            return {OutcomeCode::TreeLevelRequired};
        }

        bool carriedAxe = false;
        const AxeDefinition* selected = nullptr;
        const ChopRate* rate = nullptr;
        for (const auto& slot : player.inventory.slots()) {
            if (!slot) {
                continue;
            }
            const auto axe = std::ranges::find(content_.axes, slot->item, &AxeDefinition::item);
            const auto candidateRate = std::ranges::find(tree.rates, slot->item, &ChopRate::axe);
            if (axe == content_.axes.end() || candidateRate == tree.rates.end()) {
                continue;
            }
            carriedAxe = true;
            if (level >= axe->requiredLevel && (!selected || axe->tier > selected->tier)) {
                selected = &*axe;
                rate = &*candidateRate;
            }
        }
        if (!rate) {
            return {carriedAxe ? OutcomeCode::AxeLevelRequired : OutcomeCode::AxeRequired};
        }
        if (!player.inventory.canAdd(*content_.findItem(tree.product.item), tree.product.quantity)) {
            return {OutcomeCode::InventoryFull};
        }
        return {OutcomeCode::Accepted, &tree, rate};
    }

    void GameWorld::advanceChop(PlayerId id, Player& player, Outcomes& outcomes)
    {
        auto& interaction = *player.interaction;
        const auto target = std::get<ObjectRef>(interaction.target);
        const auto [code, tree, rate] = canChop(player, target);
        if (code != OutcomeCode::Accepted) {
            finishInteraction(id, player, code, outcomes);
            return;
        }

        auto& object = objects_.at(target.id);
        if (const auto* approach = std::get_if<Approach>(&interaction.action);
            approach && approach->stepsTaken < approach->route.size()) {
            return;
        }
        const auto edge = reachableObjectEdge(player.position, object);
        if (!edge) {
            finishInteraction(id, player, OutcomeCode::InterruptedRoute, outcomes);
            return;
        }
        if (std::holds_alternative<Approach>(interaction.action)) {
            player.facing = world::facingForStep(edge->x - player.position.x, edge->y - player.position.y);
            interaction.action = WoodcuttingAction{rate->axe, tick_, std::uint64_t{tick_} + tree->attemptTicks};
            return;
        }

        auto& action = std::get<WoodcuttingAction>(interaction.action);
        if (action.axe != rate->axe) {
            action.axe = rate->axe;
            action.poseStartTick = tick_;
        }
        if (action.nextAttemptTick > tick_) {
            return;
        }

        if (!rollSkillingSuccess(player.skills.woodcuttingLevel(), rate->low, rate->high)) {
            action.nextAttemptTick = std::uint64_t{tick_} + tree->attemptTicks;
            return;
        }

        const auto range = tree->maximumRespawnTicks - tree->minimumRespawnTicks;
        const auto respawn = std::uint64_t{tick_} + tree->minimumRespawnTicks +
            (range > 0 ? roll(range + 1) : 0);
        const auto& item = *content_.findItem(tree->product.item);
        if (!player.inventory.add(item, tree->product.quantity)) {
            finishInteraction(id, player, OutcomeCode::InventoryFull, outcomes);
            return;
        }
        // All fallible checks and draws are complete. Publish the reward and
        // the replacement stage together at the end of this tick.
        player.skills.addWoodcuttingExperience(tree->experience);
        depleteResource(id, player, object, respawn, outcomes);
    }
}
