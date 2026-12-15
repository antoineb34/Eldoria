#include "GameplayGateway.h"

#include <array>
#include <stdexcept>
#include <type_traits>
#include <utility>

namespace eld::elserver
{
    namespace
    {
        constexpr std::array EquipmentSlots{
            game::EquipmentSlot::Head, game::EquipmentSlot::Cape, game::EquipmentSlot::Neck,
            game::EquipmentSlot::Weapon, game::EquipmentSlot::Torso, game::EquipmentSlot::Shield,
            game::EquipmentSlot::Legs, game::EquipmentSlot::Hands, game::EquipmentSlot::Feet,
            game::EquipmentSlot::Ring, game::EquipmentSlot::Ammunition
        };
        static_assert(EquipmentSlots.size() == protocol::EquipmentSlotCount);

        game::EquipmentSlot toGame(protocol::EquipmentSlot slot)
        {
            const auto index = static_cast<std::size_t>(slot);
            return index < EquipmentSlots.size() ? EquipmentSlots[index] : game::EquipmentSlot::Count;
        }

        game::PlayerCommand toGame(game::PlayerId actor, const protocol::GameplayRequest& request)
        {
            game::PlayerCommand command;
            command.player = actor;
            std::visit([&command](const auto& intent) {
                using Intent = std::decay_t<decltype(intent)>;
                if constexpr (std::is_same_v<Intent, protocol::WalkRequest>) {
                    game::WalkCommand walk;
                    walk.sequence = intent.sequence;
                    walk.source = {intent.source.x, intent.source.y, intent.source.plane};
                    walk.route.reserve(intent.steps.size());
                    auto tile = walk.source;
                    for (const auto& step : intent.steps) {
                        tile.x += step.dx;
                        tile.y += step.dy;
                        walk.route.push_back(tile);
                    }
                    command.intent = std::move(walk);
                } else if constexpr (std::is_same_v<Intent, protocol::ChopRequest>) {
                    command.intent = game::ChopCommand{intent.sequence,
                        {static_cast<game::WorldObjectId>(intent.target.id), intent.target.revision}};
                } else if constexpr (std::is_same_v<Intent, protocol::DropRequest>) {
                    command.intent = game::DropCommand{intent.sequence, intent.slot,
                        intent.inventoryRevision, intent.quantity};
                } else if constexpr (std::is_same_v<Intent, protocol::TakeRequest>) {
                    command.intent = game::TakeCommand{
                        intent.sequence, static_cast<game::GroundItemId>(intent.groundItemId)};
                } else if constexpr (std::is_same_v<Intent, protocol::CancelActionRequest>) {
                    command.intent = game::CancelCommand{intent.sequence, intent.actionSequence};
                } else if constexpr (std::is_same_v<Intent, protocol::EquipRequest>) {
                    command.intent = game::EquipCommand{intent.sequence, intent.inventorySlot,
                        intent.inventoryRevision, intent.equipmentRevision};
                } else if constexpr (std::is_same_v<Intent, protocol::UnequipRequest>) {
                    command.intent = game::UnequipCommand{intent.sequence, toGame(intent.slot),
                        intent.inventoryRevision, intent.equipmentRevision};
                } else if constexpr (std::is_same_v<Intent, protocol::MineRequest>) {
                    command.intent = game::MineCommand{intent.sequence,
                        {static_cast<game::WorldObjectId>(intent.target.id), intent.target.revision}};
                } else if constexpr (std::is_same_v<Intent, protocol::LightLogRequest>) {
                    command.intent = game::LightLogCommand{intent.sequence, intent.tinderboxSlot,
                        intent.logSlot, intent.inventoryRevision};
                } else {
                    static_assert(std::is_same_v<Intent, protocol::AttackNpcRequest>);
                    command.intent = game::AttackNpcCommand{intent.sequence,
                        {static_cast<game::NpcId>(intent.target.id), intent.target.generation}};
                }
            }, request);
            return command;
        }

        protocol::OutcomeCode toWire(game::OutcomeCode code)
        {
            using Game = game::OutcomeCode;
            using Wire = protocol::OutcomeCode;
            switch (code) {
                case Game::Accepted: return Wire::Accepted;
                case Game::Completed: return Wire::Completed;
                case Game::AlreadyActive: return Wire::AlreadyActive;
                case Game::Duplicate: return Wire::Duplicate;
                case Game::InvalidSequence: return Wire::InvalidSequence;
                case Game::UnknownPlayer: return Wire::UnknownPlayer;
                case Game::InvalidWalk: return Wire::InvalidWalk;
                case Game::StaleTarget: return Wire::StaleTarget;
                case Game::TargetUnavailable: return Wire::TargetUnavailable;
                case Game::WrongPlane: return Wire::WrongPlane;
                case Game::NoRoute: return Wire::NoRoute;
                case Game::InterruptedRoute: return Wire::InterruptedRoute;
                case Game::TreeLevelRequired: return Wire::TreeLevelRequired;
                case Game::AxeRequired: return Wire::AxeRequired;
                case Game::AxeLevelRequired: return Wire::AxeLevelRequired;
                case Game::InventoryFull: return Wire::InventoryFull;
                case Game::StaleInventory: return Wire::StaleInventory;
                case Game::InvalidSlot: return Wire::InvalidSlot;
                case Game::InvalidQuantity: return Wire::InvalidQuantity;
                case Game::GroundCapacity: return Wire::GroundCapacity;
                case Game::Cancelled: return Wire::Cancelled;
                case Game::Replaced: return Wire::Replaced;
                case Game::StaleEquipment: return Wire::StaleEquipment;
                case Game::NotEquippable: return Wire::NotEquippable;
                case Game::EquipmentLevelRequired: return Wire::EquipmentLevelRequired;
                case Game::WeaponRequired: return Wire::WeaponRequired;
                case Game::ActorDead: return Wire::ActorDead;
                case Game::InterruptedByCombat: return Wire::InterruptedByCombat;
                case Game::MiningLevelRequired: return Wire::MiningLevelRequired;
                case Game::PickaxeRequired: return Wire::PickaxeRequired;
                case Game::PickaxeLevelRequired: return Wire::PickaxeLevelRequired;
                case Game::FiremakingLevelRequired: return Wire::FiremakingLevelRequired;
                case Game::InvalidFiremakingItems: return Wire::InvalidFiremakingItems;
                case Game::FiremakingTileUnavailable: return Wire::FiremakingTileUnavailable;
                case Game::FireCapacity: return Wire::FireCapacity;
            }
            throw std::logic_error("Unknown Gameplay outcome code");
        }

        protocol::WalkOutcome toWire(game::WalkOutcome outcome)
        {
            switch (outcome) {
                case game::WalkOutcome::None: return protocol::WalkOutcome::None;
                case game::WalkOutcome::Accepted: return protocol::WalkOutcome::Accepted;
                case game::WalkOutcome::Rejected: return protocol::WalkOutcome::Rejected;
                case game::WalkOutcome::Interrupted: return protocol::WalkOutcome::Interrupted;
            }
            throw std::logic_error("Unknown Gameplay walk outcome");
        }

        protocol::Tile toWire(world::TilePosition tile)
        {
            return {static_cast<std::uint16_t>(tile.x), static_cast<std::uint16_t>(tile.y),
                    static_cast<std::uint8_t>(tile.plane)};
        }

        protocol::ItemStackState toWire(game::ItemStack stack)
        {
            return {static_cast<std::uint32_t>(stack.item), stack.quantity};
        }

        protocol::ActorPose actorPose(game::PlayerId id, const game::Player& player)
        {
            if (player.interaction) {
                const auto& interaction = *player.interaction;
                if (const auto* action = std::get_if<game::WoodcuttingAction>(&interaction.action)) {
                    return {id, protocol::ActorPoseKind::Chop, protocol::ChopPose{
                        interaction.sequence, static_cast<std::uint32_t>(action->axe),
                        action->poseStartTick}};
                }
                if (std::holds_alternative<game::MiningAction>(interaction.action) ||
                    std::holds_alternative<game::LightLogAction>(interaction.action)) {
                    return {id, protocol::ActorPoseKind::Idle, std::nullopt};
                }
                const auto* melee = std::get_if<game::MeleeAction>(&interaction.action);
                const auto pose = melee && melee->inRange ?
                    protocol::ActorPoseKind::Idle : protocol::ActorPoseKind::Approach;
                return {id, pose, std::nullopt};
            }
            const auto kind = player.stepsTaken < player.route.size() ?
                protocol::ActorPoseKind::Walk : protocol::ActorPoseKind::Idle;
            return {id, kind, std::nullopt};
        }

        protocol::ActionStatus actionStatus(const game::GameWorld& world, const game::Player& player)
        {
            if (!player.interaction) {
                return {};
            }
            const auto& interaction = *player.interaction;
            if (const auto* melee = std::get_if<game::MeleeAction>(&interaction.action)) {
                return {protocol::ActionKind::Attack,
                    melee->inRange ? protocol::ActionPhase::Working : protocol::ActionPhase::Approaching,
                    interaction.sequence};
            }
            if (std::holds_alternative<eld::world::TilePosition>(interaction.target)) {
                return {};
            }
            const auto* target = std::get_if<game::ObjectRef>(&interaction.target);
            if (target) {
                const auto object = world.objects().find(target->id);
                if (object != world.objects().end() &&
                    std::holds_alternative<game::RockId>(object->second.definition)) {
                    return {};
                }
            }
            const auto kind = target ? protocol::ActionKind::Chop : protocol::ActionKind::Take;
            const auto phase = std::holds_alternative<game::WoodcuttingAction>(interaction.action) ?
                protocol::ActionPhase::Working : protocol::ActionPhase::Approaching;
            return {kind, phase, interaction.sequence};
        }

        protocol::LifePhase toWire(game::LifePhase phase)
        {
            switch (phase) {
                case game::LifePhase::Alive: return protocol::LifePhase::Alive;
                case game::LifePhase::Dying: return protocol::LifePhase::Dying;
                case game::LifePhase::WaitingRespawn: return protocol::LifePhase::WaitingRespawn;
            }
            throw std::logic_error("Unknown gameplay life phase");
        }

        protocol::HealthState toWire(game::Health health)
        {
            return {health.current, health.maximum};
        }

        protocol::CombatActorRef toWire(const game::ActorRef& ref)
        {
            if (const auto* player = std::get_if<game::PlayerRef>(&ref)) {
                return {protocol::CombatActorKind::Player, player->id, player->generation};
            }
            const auto npc = std::get<game::NpcRef>(ref);
            return {protocol::CombatActorKind::Npc, static_cast<std::uint32_t>(npc.id), npc.generation};
        }

        protocol::CombatSkillState skillState(const game::SkillBook& skills, game::Skill skill)
        {
            return {skills.experience(skill), skills.level(skill)};
        }

        protocol::CombatOwner combatOwner(game::PlayerId recipient, const game::Player& player)
        {
            protocol::CombatOwner owner;
            owner.playerId = recipient;
            owner.equipmentRevision = player.equipment.revision();
            const auto& slots = player.equipment.slots();
            for (std::size_t index = 0; index < EquipmentSlots.size(); ++index) {
                if (const auto& slot = slots[static_cast<std::size_t>(EquipmentSlots[index])]) {
                    owner.equipment[index] = toWire(*slot);
                }
            }
            owner.health = toWire(player.health);
            owner.attack = skillState(player.skills, game::Skill::Attack);
            owner.strength = skillState(player.skills, game::Skill::Strength);
            owner.defence = skillState(player.skills, game::Skill::Defence);
            owner.hitpoints = skillState(player.skills, game::Skill::Hitpoints);
            return owner;
        }

        bool actorVisible(const game::GameWorld& world, game::PlayerId viewer,
                          int plane, const game::ActorRef& ref)
        {
            if (const auto* player = std::get_if<game::PlayerRef>(&ref)) {
                const auto actor = world.players().find(player->id);
                return player->id == viewer || (actor != world.players().end() &&
                    actor->second.generation == player->generation && actor->second.position.plane == plane);
            }
            const auto npc = std::get<game::NpcRef>(ref);
            const auto actor = world.npcs().find(npc.id);
            return actor != world.npcs().end() && actor->second.ref == npc &&
                actor->second.position.plane == plane;
        }

        void appendVisibleCombatEvents(const game::GameWorld& world, game::PlayerId viewer,
                                       int plane, std::vector<protocol::CombatEvent>& visible)
        {
            for (const auto& event : world.combatEvents()) {
                if (const auto* swing = std::get_if<game::MeleeSwing>(&event)) {
                    if (actorVisible(world, viewer, plane, swing->attacker) ||
                        actorVisible(world, viewer, plane, swing->target)) {
                        visible.emplace_back(protocol::MeleeSwing{swing->tick, swing->serial,
                            toWire(swing->attacker), toWire(swing->target),
                            static_cast<std::uint32_t>(swing->weapon), swing->accurate, swing->damage,
                            swing->targetHpAfter});
                    }
                } else {
                    const auto& life = std::get<game::LifeChanged>(event);
                    const auto* player = std::get_if<game::PlayerRef>(&life.actor);
                    if (life.tile.plane == plane || (player && player->id == viewer)) {
                        visible.emplace_back(protocol::LifeChanged{
                            life.tick, toWire(life.actor), toWire(life.phase), toWire(life.tile)});
                    }
                }
            }
        }

        PlayerGameplayEvent toWire(std::uint32_t tick, const game::CommandOutcome& outcome)
        {
            if (outcome.phase == game::OutcomePhase::Terminal) {
                return {outcome.player, protocol::ActionOutcome{
                    tick, outcome.sequence, toWire(outcome.code)}};
            }
            return {outcome.player, protocol::CommandReceipt{
                tick, outcome.sequence, toWire(outcome.code), outcome.relatedActionSequence}};
        }
    }

    std::vector<PlayerGameplayEvent> advanceGameplayTick(
        game::GameWorld& world, std::span<const ReceivedCommand> received)
    {
        std::vector<game::PlayerCommand> commands;
        commands.reserve(received.size());
        for (const auto& command : received) {
            if (const auto* request = std::get_if<protocol::GameplayRequest>(&command.value)) {
                commands.push_back(toGame(command.playerId, *request));
            }
        }

        const auto outcomes = world.advanceTick(std::move(commands));
        const auto tick = world.tick();
        std::vector<PlayerGameplayEvent> events;
        events.reserve(outcomes.size() + received.size());
        auto next = outcomes.begin();
        for (const auto& command : received) {
            if (const auto* duplicate = std::get_if<DuplicateCommand>(&command.value)) {
                events.push_back({command.playerId, protocol::CommandReceipt{
                    tick, duplicate->sequence, protocol::OutcomeCode::Duplicate}});
                continue;
            }
            const auto& request = std::get<protocol::GameplayRequest>(command.value);
            const auto sequence = protocol::commandSequence(request);
            while (next != outcomes.end() && next->phase == game::OutcomePhase::Terminal) {
                events.push_back(toWire(tick, *next++));
            }
            if (next == outcomes.end() || next->player != command.playerId ||
                next->sequence != sequence) {
                throw std::logic_error("Gameplay receipt does not match ingress order");
            }
            events.push_back(toWire(tick, *next++));
        }
        for (; next != outcomes.end(); ++next) {
            events.push_back(toWire(tick, *next));
        }
        return events;
    }

    protocol::GameplayTick makeGameplayView(
        const game::GameWorld& world, game::PlayerId recipient,
        std::span<const PlayerGameplayEvent> events, std::uint32_t compatibilityId)
    {
        static_assert(game::Inventory::SlotCount == protocol::InventorySlots);
        const auto& owner = world.players().at(recipient);
        protocol::GameplayTick view;
        view.world.tick = view.owner.tick = view.actors.tick = world.tick();
        view.world.lastWalkSequence = owner.lastWalkSequence;
        view.world.walkOutcome = toWire(owner.outcome);
        view.world.stepsTaken = static_cast<std::uint16_t>(owner.stepsTaken);
        view.owner.playerId = recipient;
        view.owner.inventoryRevision = owner.inventory.revision();
        for (std::size_t index = 0; index < game::Inventory::SlotCount; ++index) {
            if (const auto& slot = owner.inventory.slots()[index]) {
                view.owner.inventory[index] = toWire(*slot);
            }
        }
        view.owner.woodcuttingExperience = owner.skills.woodcuttingExperience();
        view.owner.woodcuttingLevel = owner.skills.woodcuttingLevel();
        view.owner.action = actionStatus(world, owner);
        auto& combat = view.combat.emplace();
        combat.owner = combatOwner(recipient, owner);
        if (compatibilityId == protocol::SkillingDraftContentId) {
            auto& viewSkills = view.skilling.emplace();
            viewSkills.ownerId = recipient;
            viewSkills.miningExperience = owner.skills.experience(game::Skill::Mining);
            viewSkills.miningLevel = owner.skills.level(game::Skill::Mining);
            viewSkills.firemakingExperience = owner.skills.experience(game::Skill::Firemaking);
            viewSkills.firemakingLevel = owner.skills.level(game::Skill::Firemaking);
            for (const auto& [id, fire] : world.activeFires()) {
                if (fire.tile.plane == owner.position.plane) {
                    viewSkills.fires.push_back({
                        static_cast<std::uint32_t>(id), toWire(fire.tile), fire.startTick, fire.expiryTick});
                }
            }
        }

        for (const auto& [id, player] : world.players()) {
            view.world.players.push_back({
                id, toWire(player.position), static_cast<protocol::Facing>(player.facing)});
            view.actors.entries.push_back(actorPose(id, player));
            if (view.skilling && player.position.plane == owner.position.plane && player.interaction) {
                const auto& interaction = *player.interaction;
                if (const auto* mine = std::get_if<game::MiningAction>(&interaction.action)) {
                    view.skilling->poses.push_back({id, protocol::WorkKind::Mine, interaction.sequence,
                        static_cast<std::uint32_t>(mine->pickaxe), mine->poseStartTick});
                } else if (const auto* light = std::get_if<game::LightLogAction>(&interaction.action)) {
                    view.skilling->poses.push_back({id, protocol::WorkKind::LightLog, interaction.sequence,
                        static_cast<std::uint32_t>(light->tinderbox), light->poseStartTick});
                }
            }
            const auto& weapon = player.equipment.weapon();
            combat.players.push_back({id, player.generation,
                weapon ? static_cast<std::uint32_t>(weapon->item) : 0,
                toWire(player.health), toWire(player.phase)});
        }
        for (const auto& [id, npc] : world.npcs()) {
            if (npc.position.plane == owner.position.plane && npc.phase != game::LifePhase::WaitingRespawn) {
                combat.npcs.push_back({{static_cast<std::uint32_t>(id), npc.ref.generation},
                    static_cast<std::uint32_t>(npc.definition), toWire(npc.position),
                    static_cast<protocol::Facing>(npc.facing), 1, toWire(npc.health), toWire(npc.phase)});
            }
        }
        appendVisibleCombatEvents(world, recipient, owner.position.plane, view.combatEvents);

        for (const auto& [id, object] : world.objects()) {
            const auto& placement = object.placement;
            const auto* tree = std::get_if<game::TreeId>(&object.definition);
            if (!tree) {
                if (view.skilling && placement.anchor.plane == owner.position.plane) {
                    view.skilling->rocks.push_back({
                        {static_cast<std::uint32_t>(id), object.ref.revision},
                        static_cast<std::uint32_t>(std::get<game::RockId>(object.definition)), toWire(placement.anchor),
                        static_cast<std::uint8_t>(placement.width), static_cast<std::uint8_t>(placement.length),
                        object.ready() ? protocol::ObjectStage::Ready : protocol::ObjectStage::Depleted,
                        placement.placementKey});
                }
                continue;
            }
            view.objects.push_back({
                {static_cast<std::uint32_t>(id), object.ref.revision},
                static_cast<std::uint32_t>(*tree), placement.placementKey,
                toWire(placement.anchor), static_cast<std::uint8_t>(placement.width),
                static_cast<std::uint8_t>(placement.length),
                object.ready() ? protocol::ObjectStage::Ready : protocol::ObjectStage::Depleted});
        }
        for (const auto& pile : world.visibleGroundItems(recipient)) {
            view.groundItems.push_back({
                static_cast<std::uint32_t>(pile.id), toWire(pile.stack), toWire(pile.tile)});
        }
        for (const auto& [player, event] : events) {
            if (player == recipient) {
                view.events.push_back(event);
            }
        }
        return view;
    }
}
