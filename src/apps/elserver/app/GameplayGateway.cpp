#include "GameplayGateway.h"

#include <stdexcept>
#include <type_traits>
#include <utility>

namespace eld::elserver
{
    namespace
    {
        bool isMeleeRequest(const protocol::GameplayRequest& request)
        {
            return std::holds_alternative<protocol::EquipRequest>(request) ||
                std::holds_alternative<protocol::UnequipRequest>(request) ||
                std::holds_alternative<protocol::AttackNpcRequest>(request);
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
                } else {
                    throw std::logic_error("Non-woodcutting request reached the woodcutting gateway");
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
                return {id, protocol::ActorPoseKind::Approach, std::nullopt};
            }
            const auto kind = player.stepsTaken < player.route.size() ?
                protocol::ActorPoseKind::Walk : protocol::ActorPoseKind::Idle;
            return {id, kind, std::nullopt};
        }

        protocol::ActionStatus actionStatus(const game::Player& player)
        {
            if (!player.interaction) {
                return {};
            }
            const auto& interaction = *player.interaction;
            const auto kind = std::holds_alternative<game::ObjectRef>(interaction.target) ?
                protocol::ActionKind::Chop : protocol::ActionKind::Take;
            const auto phase = std::holds_alternative<game::WoodcuttingAction>(interaction.action) ?
                protocol::ActionPhase::Working : protocol::ActionPhase::Approaching;
            return {kind, phase, interaction.sequence};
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
            if (const auto* request = std::get_if<protocol::GameplayRequest>(&command.value);
                request && !isMeleeRequest(*request)) {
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
            // The published woodcutting catalog has no melee profile.
            if (isMeleeRequest(request)) {
                events.push_back({command.playerId, protocol::CommandReceipt{
                    tick, sequence, protocol::OutcomeCode::TargetUnavailable}});
                continue;
            }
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
        std::span<const PlayerGameplayEvent> events)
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
        view.owner.action = actionStatus(owner);

        for (const auto& [id, player] : world.players()) {
            view.world.players.push_back({
                id, toWire(player.position), static_cast<protocol::Facing>(player.facing)});
            view.actors.entries.push_back(actorPose(id, player));
        }
        for (const auto& [id, object] : world.objects()) {
            const auto& placement = object.placement;
            view.objects.push_back({
                {static_cast<std::uint32_t>(id), object.ref.revision},
                static_cast<std::uint32_t>(placement.tree), placement.placementKey,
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
