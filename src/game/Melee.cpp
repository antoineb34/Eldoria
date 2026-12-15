#include "GameWorld.h"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <utility>

namespace eld::game
{
    namespace
    {
        std::uint32_t accuracyRoll(int effectiveLevel, int bonus)
        {
            return static_cast<std::uint32_t>(effectiveLevel * std::max(0, bonus + 64));
        }
    }

    OutcomeCode GameWorld::startAttack(PlayerId id, Player& player, const AttackNpcCommand& command,
                                        Outcomes& outcomes)
    {
        const auto found = npcs_.find(command.target.id);
        const auto* npc = livingNpc(command.target);
        const auto& weapon = player.equipment.weapon();
        const auto target = InteractionTarget{command.target};
        if (npc && weapon && player.interaction && player.interaction->target == target &&
            player.position.plane == npc->position.plane) {
            return OutcomeCode::AlreadyActive;
        }
        finishInteraction(id, player, OutcomeCode::Replaced, outcomes);
        if (found == npcs_.end() || found->second.ref != command.target) {
            return OutcomeCode::StaleTarget;
        }
        if (!npc) {
            return OutcomeCode::TargetUnavailable;
        }
        if (player.position.plane != npc->position.plane) {
            return OutcomeCode::WrongPlane;
        }
        if (!weapon) {
            return OutcomeCode::WeaponRequired;
        }
        auto approach = planMeleeApproach(*npc, player.position, false);
        if (!approach) {
            return OutcomeCode::NoRoute;
        }
        const bool inRange = approach->route.empty();
        startApproach(player, command.sequence, target, {});
        player.interaction->action = MeleeAction{std::move(*approach), npc->position, inRange};
        return OutcomeCode::Accepted;
    }

    Npc* GameWorld::livingNpc(NpcRef ref)
    {
        const auto found = npcs_.find(ref.id);
        if (found == npcs_.end() || found->second.ref != ref || found->second.phase != LifePhase::Alive) {
            return nullptr;
        }
        return &found->second;
    }

    bool GameWorld::inMeleeRange(const world::TilePosition& from, const world::TilePosition& target) const
    {
        return from.plane == target.plane && std::abs(from.x - target.x) + std::abs(from.y - target.y) == 1 &&
            world_.canMove(from, target);
    }

    bool GameWorld::withinLeash(const Npc& npc, const world::TilePosition& tile) const
    {
        return tile.plane == npc.home.plane &&
            std::max(std::abs(tile.x - npc.home.x), std::abs(tile.y - npc.home.y)) <=
                content_.findNpc(npc.definition)->leashRadius;
    }

    world::PathBounds GameWorld::npcLeash(const Npc& npc) const
    {
        const auto radius = content_.findNpc(npc.definition)->leashRadius;
        return {npc.home.x - radius, npc.home.y - radius,
                npc.home.x + radius + 1, npc.home.y + radius + 1};
    }

    std::optional<Approach> GameWorld::planMeleeApproach(
        const Npc& npc, const world::TilePosition& player, bool movingNpc) const
    {
        const auto source = movingNpc ? npc.position : player;
        const auto target = movingNpc ? player : npc.position;
        if (withinLeash(npc, source) && inMeleeRange(source, target)) {
            return Approach{};
        }

        const std::array<world::TilePosition, 4> edges{{
            {target.x, target.y + 1, target.plane}, {target.x + 1, target.y, target.plane},
            {target.x, target.y - 1, target.plane}, {target.x - 1, target.y, target.plane},
        }};
        std::optional<world::PathResult> best;
        for (const auto& edge : edges) {
            if (!withinLeash(npc, edge) || !walkable(edge) || !inMeleeRange(edge, target)) {
                continue;
            }
            auto path = findApproachPath(source, edge,
                movingNpc ? std::optional{npcLeash(npc)} : std::nullopt);
            if (!path) {
                continue;
            }
            if (movingNpc && !std::ranges::all_of(path->tiles, [&](const auto& tile) {
                    return npcTileFree(tile, npc.ref.id);
                })) {
                continue;
            }
            if (!best || path->steps < best->steps ||
                (path->steps == best->steps && path->turns < best->turns)) {
                best = std::move(path);
            }
        }
        if (best) {
            return Approach{std::move(best->tiles)};
        }
        return std::nullopt;
    }

    void GameWorld::prepareMeleeApproaches(Outcomes& outcomes)
    {
        for (auto& [id, player] : players_) {
            if (!player.interaction) {
                continue;
            }
            auto* action = std::get_if<MeleeAction>(&player.interaction->action);
            if (!action) {
                continue;
            }
            const auto* npc = livingNpc(std::get<NpcRef>(player.interaction->target));
            if (!npc) {
                finishInteraction(id, player, OutcomeCode::TargetUnavailable, outcomes);
                continue;
            }

            if (withinLeash(*npc, player.position) && inMeleeRange(player.position, npc->position)) {
                action->approach = {};
                action->plannedTarget = npc->position;
                action->inRange = true;
                continue;
            }
            action->inRange = false;
            if (action->plannedTarget == npc->position &&
                action->approach.stepsTaken < action->approach.route.size()) {
                continue;
            }
            auto approach = planMeleeApproach(*npc, player.position, false);
            if (!approach) {
                finishInteraction(id, player, OutcomeCode::NoRoute, outcomes);
                continue;
            }
            action->approach = std::move(*approach);
            action->plannedTarget = npc->position;
        }
    }

    void GameWorld::advanceCombat(Outcomes& outcomes)
    {
        std::vector<PlayerId> ordered;
        for (const auto& [id, player] : players_) {
            if (player.interaction && std::holds_alternative<MeleeAction>(player.interaction->action)) {
                ordered.push_back(id);
            }
        }
        std::ranges::sort(ordered, {}, [this](PlayerId id) { return players_.at(id).interaction->order; });
        for (const auto id : ordered) {
            auto& player = players_.at(id);
            if (player.interaction) {
                playerSwing(id, player, outcomes);
            }
        }
        for (auto& [id, npc] : npcs_) {
            if (npc.phase == LifePhase::Alive) {
                npcSwing(npc, outcomes);
            }
        }
    }

    void GameWorld::playerSwing(PlayerId id, Player& player, Outcomes& outcomes)
    {
        const auto target = std::get<NpcRef>(player.interaction->target);
        auto* npc = livingNpc(target);
        if (!npc) {
            finishInteraction(id, player, OutcomeCode::TargetUnavailable, outcomes);
            return;
        }

        auto& action = std::get<MeleeAction>(player.interaction->action);
        action.inRange = withinLeash(*npc, player.position) && inMeleeRange(player.position, npc->position);
        if (!action.inRange) {
            return;
        }
        player.facing = world::facingForStep(npc->position.x - player.position.x,
                                             npc->position.y - player.position.y);
        const auto* weapon = player.equipment.weapon() ?
            content_.findEquipment(player.equipment.weapon()->item) : nullptr;
        if (!weapon) {
            finishInteraction(id, player, OutcomeCode::WeaponRequired, outcomes);
            return;
        }
        if (player.nextAttackTick > tick_) {
            return;
        }

        const auto& stats = *content_.findNpc(npc->definition);
        constexpr int AccurateAttackBonus = 3;
        const auto attack = accuracyRoll(player.skills.level(Skill::Attack) + 8 + AccurateAttackBonus,
                                         weapon->stabAttack);
        const auto defence = accuracyRoll(stats.defenceLevel + 9, stats.stabDefence);
        const auto strength = accuracyRoll(player.skills.level(Skill::Strength) + 8, weapon->meleeStrength);
        const auto maxHit = static_cast<std::uint16_t>((strength + 320) / 640);
        const auto swing = rollSwing(PlayerRef{id, player.generation}, target, weapon->item,
                                     attack, defence, maxHit, npc->health);
        if (swing.damage != 0) {
            const auto contribution = std::ranges::find(npc->contributions, id, &Npc::Contribution::player);
            if (contribution == npc->contributions.end()) {
                npc->contributions.push_back({id, swing.damage});
            } else {
                contribution->damage += swing.damage;
            }
        }
        commitSwing(swing, npc->health);
        player.nextAttackTick = std::uint64_t{tick_} + weapon->attackTicks;
        if (swing.damage != 0) {
            player.skills.addExperience(Skill::Attack, 40u * swing.damage);
            player.skills.addExperience(Skill::Hitpoints, 133u * swing.damage / 10u);
            player.health.maximum = player.skills.level(Skill::Hitpoints);
        }

        if (npc->health.current == 0) {
            if (stats.loot) {
                const auto winner = std::ranges::max_element(npc->contributions, {}, &Npc::Contribution::damage);
                npc->pendingLoot = Npc::LootAward{winner->player, *stats.loot};
            }
            npc->phase = LifePhase::Dying;
            npc->phaseUntilTick = std::uint64_t{tick_} + stats.deathTicks;
            npc->retaliatingTo.reset();
            combatEvents_.push_back(LifeChanged{tick_, npc->ref, npc->phase, npc->position});
            finishInteraction(id, player, OutcomeCode::Completed, outcomes);
            finishTargetInteractions(target, outcomes);
        } else if (!retaliationTarget(*npc)) {
            npc->retaliatingTo = PlayerRef{id, player.generation};
            npc->returningHome = false;
            npc->nextAttackTick = std::max(npc->nextAttackTick, std::uint64_t{tick_} + stats.retaliationDelayTicks);
        }
    }

    Player* GameWorld::retaliationTarget(const Npc& npc)
    {
        if (!npc.retaliatingTo) {
            return nullptr;
        }
        const auto player = players_.find(npc.retaliatingTo->id);
        if (player == players_.end() || player->second.generation != npc.retaliatingTo->generation ||
            player->second.phase != LifePhase::Alive || !withinLeash(npc, player->second.position)) {
            return nullptr;
        }
        return &player->second;
    }

    void GameWorld::npcSwing(Npc& npc, Outcomes& outcomes)
    {
        auto* target = retaliationTarget(npc);
        if (!target || !inMeleeRange(npc.position, target->position)) {
            return;
        }
        npc.facing = world::facingForStep(target->position.x - npc.position.x,
                                         target->position.y - npc.position.y);
        if (npc.nextAttackTick > tick_) {
            return;
        }

        const auto ref = *npc.retaliatingTo;
        const auto& stats = *content_.findNpc(npc.definition);
        const auto* weapon = target->equipment.weapon() ?
            content_.findEquipment(target->equipment.weapon()->item) : nullptr;
        const auto defence = accuracyRoll(target->skills.level(Skill::Defence) + 8,
                                          weapon ? weapon->crushDefence : 0);
        const auto swing = rollSwing(npc.ref, ref, {}, stats.attackRoll, defence, stats.maxHit, target->health);
        commitSwing(swing, target->health);
        npc.nextAttackTick = std::uint64_t{tick_} + stats.attackTicks;
        if (target->health.current == 0) {
            defeatPlayer(ref, *target, outcomes);
        } else if (swing.damage != 0 && target->interaction &&
                   !std::holds_alternative<NpcRef>(target->interaction->target)) {
            finishInteraction(ref.id, *target, OutcomeCode::InterruptedByCombat, outcomes);
        }
    }

    MeleeSwing GameWorld::rollSwing(ActorRef attacker, ActorRef target, ItemId weapon,
                                    std::uint32_t attackRoll, std::uint32_t defenceRoll,
                                    std::uint16_t maxHit, const Health& health)
    {
        const auto attack = roll(attackRoll + 1);
        const auto defence = roll(defenceRoll + 1);
        const bool accurate = attack > defence;
        const auto rolled = accurate ? roll(std::uint32_t{maxHit} + 1) : 0;
        const auto damage = static_cast<std::uint16_t>(std::min(rolled, std::uint32_t{health.current}));
        return {tick_, nextSwingSerial_, attacker, target, weapon, accurate, damage,
                static_cast<std::uint16_t>(health.current - damage)};
    }

    void GameWorld::commitSwing(MeleeSwing swing, Health& target)
    {
        target.current = swing.targetHpAfter;
        ++nextSwingSerial_;
        combatEvents_.push_back(swing);
    }
}
