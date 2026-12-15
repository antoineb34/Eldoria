#include "GameWorld.h"

#include <algorithm>
#include <utility>

namespace eld::game
{
    OutcomeCode GameWorld::startMine(PlayerId id, Player& player, const MineCommand& command,
                                     Outcomes& outcomes)
    {
        const auto eligibility = canMine(player, command.target);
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

    GameWorld::MineEligibility GameWorld::canMine(const Player& player, ObjectRef target) const
    {
        const auto object = objects_.find(target.id);
        if (object == objects_.end() || object->second.ref != target) {
            return {OutcomeCode::StaleTarget};
        }
        const auto* definition = std::get_if<RockId>(&object->second.definition);
        if (!definition || !object->second.ready()) {
            return {OutcomeCode::TargetUnavailable};
        }
        if (player.position.plane != object->second.placement.anchor.plane) {
            return {OutcomeCode::WrongPlane};
        }

        const auto& rock = *content_.findRock(*definition);
        const auto level = player.skills.level(Skill::Mining);
        if (level < rock.requiredLevel) {
            return {OutcomeCode::MiningLevelRequired};
        }
        const auto& pickaxe = *content_.pickaxe;
        if (std::ranges::none_of(player.inventory.slots(), [&pickaxe](const auto& slot) {
            return slot && slot->item == pickaxe.item;
        })) {
            return {OutcomeCode::PickaxeRequired};
        }
        if (level < pickaxe.requiredLevel) {
            return {OutcomeCode::PickaxeLevelRequired};
        }
        if (!player.inventory.canAdd(*content_.findItem(rock.product.item), rock.product.quantity)) {
            return {OutcomeCode::InventoryFull};
        }
        return {OutcomeCode::Accepted, &rock};
    }

    void GameWorld::advanceMine(PlayerId id, Player& player, Outcomes& outcomes)
    {
        auto& interaction = *player.interaction;
        const auto target = std::get<ObjectRef>(interaction.target);
        const auto [code, rock] = canMine(player, target);
        if (code != OutcomeCode::Accepted) {
            finishInteraction(id, player, code, outcomes);
            return;
        }

        auto& object = objects_.at(target.id);
        const auto* approach = std::get_if<Approach>(&interaction.action);
        if (approach && approach->stepsTaken < approach->route.size()) {
            return;
        }
        const auto edge = reachableObjectEdge(player.position, object);
        if (!edge) {
            finishInteraction(id, player, OutcomeCode::InterruptedRoute, outcomes);
            return;
        }
        const auto& pickaxe = *content_.pickaxe;
        const auto nextAttemptTick = std::uint64_t{tick_} + pickaxe.attemptTicks;
        if (approach) {
            player.facing = world::facingForStep(edge->x - player.position.x, edge->y - player.position.y);
            interaction.action = MiningAction{pickaxe.item, tick_, nextAttemptTick};
            return;
        }

        auto& action = std::get<MiningAction>(interaction.action);
        if (action.nextAttemptTick > tick_) {
            return;
        }
        if (!rollSkillingSuccess(player.skills.level(Skill::Mining), rock->low, rock->high)) {
            action.nextAttemptTick = nextAttemptTick;
            return;
        }

        const auto& product = *content_.findItem(rock->product.item);
        if (!player.inventory.add(product, rock->product.quantity)) {
            finishInteraction(id, player, OutcomeCode::InventoryFull, outcomes);
            return;
        }
        player.skills.addExperience(Skill::Mining, rock->experience);
        depleteResource(id, player, object, std::uint64_t{tick_} + rock->respawnTicks, outcomes);
    }
}
