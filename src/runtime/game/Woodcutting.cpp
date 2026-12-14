#include "GameWorld.h"

#include <algorithm>
#include <cstdlib>
#include <utility>

namespace eld::game
{
    OutcomeCode GameWorld::startChop(PlayerId id, Player& player, const ChopCommand& command,
                                     Outcomes& outcomes)
    {
        const auto eligibility = canChop(player, command.target);
        if (player.interaction && player.interaction->target == command.target &&
            eligibility.code == OutcomeCode::Accepted) {
            return OutcomeCode::AlreadyActive;
        }

        finishInteraction(id, player, OutcomeCode::Replaced, outcomes);
        if (eligibility.code != OutcomeCode::Accepted) {
            return eligibility.code;
        }

        auto approach = planTreeApproach(player, objects_.at(command.target.id));
        if (!approach) {
            return OutcomeCode::NoRoute;
        }

        if (player.stepsTaken < player.route.size()) {
            player.route.clear();
            player.outcome = WalkOutcome::Interrupted;
        }
        player.interaction = Interaction{
            command.sequence, nextInteractionOrder_++, command.target, std::move(*approach)};
        return OutcomeCode::Accepted;
    }

    GameWorld::ChopEligibility GameWorld::canChop(const Player& player, ObjectRef target) const
    {
        const auto object = objects_.find(target.id);
        if (object == objects_.end() || object->second.ref != target) {
            return {OutcomeCode::StaleTarget};
        }
        if (!object->second.ready()) {
            return {OutcomeCode::TargetUnavailable};
        }
        if (player.position.plane != object->second.placement.anchor.plane) {
            return {OutcomeCode::WrongPlane};
        }
        const auto& tree = *content_.findTree(object->second.placement.tree);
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

    std::optional<world::TilePosition> GameWorld::reachableTreeEdge(
        const world::TilePosition& standing, const WorldObject& object) const
    {
        const auto& placement = object.placement;
        const auto& anchor = placement.anchor;
        if (standing.plane != anchor.plane || !walkable(standing)) {
            return std::nullopt;
        }
        const world::TilePosition edge{
            std::clamp(standing.x, anchor.x, anchor.x + placement.width - 1),
            std::clamp(standing.y, anchor.y, anchor.y + placement.length - 1),
            anchor.plane};
        const int dx = edge.x - standing.x;
        const int dy = edge.y - standing.y;
        if (std::abs(dx) + std::abs(dy) != 1 ||
            world_.regionAt(standing)->collision.blocksOwnEdge(standing, dx, dy) ||
            world_.regionAt(edge)->collision.blocksOwnEdge(edge, -dx, -dy)) {
            return std::nullopt;
        }
        return edge;
    }

    std::optional<Approach> GameWorld::planTreeApproach(const Player& player, const WorldObject& object) const
    {
        if (reachableTreeEdge(player.position, object)) {
            return Approach{};
        }

        std::optional<world::PathResult> best;
        const auto consider = [&](world::TilePosition candidate) {
            const auto distance = std::max(std::abs(candidate.x - player.position.x),
                                           std::abs(candidate.y - player.position.y));
            if (distance > content_.maxApproachSteps || !reachableTreeEdge(candidate, object)) {
                return;
            }
            auto path = pathfinder_.findPath(world_, player.position, candidate);
            if (path.status == world::PathStatus::Success && path.steps <= content_.maxApproachSteps &&
                (!best || path.steps < best->steps ||
                 (path.steps == best->steps && path.turns < best->turns))) {
                best = std::move(path);
            }
        };

        const auto& [key, tree, anchor, width, length] = object.placement;
        for (int dx = 0; dx < width; ++dx) {
            consider({anchor.x + dx, anchor.y + length, anchor.plane});
        }
        for (int dy = 0; dy < length; ++dy) {
            consider({anchor.x + width, anchor.y + dy, anchor.plane});
        }
        for (int dx = 0; dx < width; ++dx) {
            consider({anchor.x + dx, anchor.y - 1, anchor.plane});
        }
        for (int dy = 0; dy < length; ++dy) {
            consider({anchor.x - 1, anchor.y + dy, anchor.plane});
        }

        if (best) {
            return Approach{std::move(best->tiles)};
        }
        return std::nullopt;
    }

    void GameWorld::advanceChop(PlayerId id, Player& player, Outcomes& outcomes)
    {
        auto& interaction = *player.interaction;
        const auto target = interaction.target;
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
        const auto edge = reachableTreeEdge(player.position, object);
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

        const auto level = player.skills.woodcuttingLevel();
        constexpr auto maxLevel = SkillBook::MaximumLevel;
        const auto interpolated = (rate->low * (maxLevel - level) +
            rate->high * (level - 1) + (maxLevel - 1) / 2) / (maxLevel - 1);
        constexpr std::uint32_t rollRange = 256;
        if (roll(rollRange) >= std::min(rollRange, static_cast<std::uint32_t>(interpolated + 1))) {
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
        object.respawnTick = respawn;
        ++object.ref.revision;
        finishInteraction(id, player, OutcomeCode::Completed, outcomes);
        for (auto& [otherId, other] : players_) {
            if (other.interaction && other.interaction->target == target) {
                finishInteraction(otherId, other, OutcomeCode::TargetUnavailable, outcomes);
            }
        }
    }

    void GameWorld::restoreTrees()
    {
        for (auto& [id, object] : objects_) {
            if (!object.ready() && object.respawnTick <= tick_) {
                object.respawnTick = 0;
                ++object.ref.revision;
            }
        }
    }
}
