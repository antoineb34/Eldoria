#include "GameWorld.h"

#include <algorithm>
#include <cstdlib>
#include <limits>
#include <random>
#include <stdexcept>
#include <type_traits>
#include <utility>

namespace eld::game
{
    GameWorld::GameWorld(world::World world, std::vector<world::TilePosition> spawns,
                         std::size_t playerLimit, GameplayContent content, RandomRoll random)
        : world_(std::move(world)), spawns_(std::move(spawns)), playerLimit_(playerLimit),
          content_(std::move(content)), random_(std::move(random))
    {
        std::erase_if(spawns_, [this](const auto& tile) { return !walkable(tile); });
        if (spawns_.empty()) {
            throw std::invalid_argument("GameWorld has no walkable spawn tiles");
        }

        content_.validate();
        for (const auto& stack : content_.startingItems) {
            const auto* item = content_.findItem(stack.item);
            if (!item || !startingInventory_.add(*item, stack.quantity)) {
                throw std::invalid_argument("Invalid starting inventory item " +
                    std::to_string(static_cast<std::uint32_t>(stack.item)));
            }
        }

        for (const auto& spawn : content_.treeSpawns) {
            if (spawn.width > world::World::RegionSize || spawn.length > world::World::RegionSize ||
                !world_.regionAt(spawn.anchor)) {
                throw std::invalid_argument("Invalid footprint for tree placement " + spawn.placementKey);
            }
            for (int dx = 0; dx < spawn.width; ++dx) {
                for (int dy = 0; dy < spawn.length; ++dy) {
                    const world::TilePosition tile{spawn.anchor.x + dx, spawn.anchor.y + dy, spawn.anchor.plane};
                    const auto* region = world_.regionAt(tile);
                    if (!region || !region->collision.contains(tile) || !region->collision.blocked(tile)) {
                        throw std::invalid_argument("Tree footprint must be clipped for " + spawn.placementKey);
                    }
                }
            }
            if (objects_.size() == std::numeric_limits<std::uint32_t>::max()) {
                throw std::invalid_argument("World object ID limit exceeded");
            }
            const auto id = static_cast<WorldObjectId>(objects_.size() + 1);
            objects_.emplace(id, WorldObject{{id, 1}, spawn});
        }

        spawnNpcs();
        preparePlayerRespawn();

        if (!random_) {
            random_ = [engine = std::mt19937(std::random_device{}())](std::uint32_t upperExclusive) mutable {
                return std::uniform_int_distribution<std::uint32_t>(0, upperExclusive - 1)(engine);
            };
        }
    }

    std::optional<PlayerId> GameWorld::join()
    {
        if (players_.size() >= playerLimit_ || nextPlayerId_ == 0) {
            return std::nullopt;
        }

        const auto spawn = std::ranges::find_if(spawns_, [this](const auto& tile) {
            return std::ranges::none_of(players_, [&tile](const auto& entry) {
                return entry.second.position == tile;
            });
        });
        if (spawn == spawns_.end()) {
            return std::nullopt;
        }

        Player player;
        player.position = *spawn;
        player.inventory = startingInventory_;
        player.skills.addWoodcuttingExperience(content_.startingWoodcuttingExperience);
        const auto hp = player.skills.level(Skill::Hitpoints);
        player.health = {hp, hp};
        const auto id = nextPlayerId_;
        players_.emplace(id, std::move(player));
        ++nextPlayerId_;
        return id;
    }

    void GameWorld::leave(PlayerId id)
    {
        players_.erase(id);
    }

    std::vector<CommandOutcome> GameWorld::advanceTick(std::vector<PlayerCommand> commands)
    {
        if (tick_ == std::numeric_limits<std::uint32_t>::max()) {
            throw std::runtime_error("Simulation tick counter exhausted");
        }
        Outcomes outcomes;
        // Each command can end one interaction in addition to its receipt.
        // Expiry and action resolution can each end an interaction per player.
        outcomes.reserve(2 * commands.size() + 3 * players_.size());
        combatEvents_.clear();
        combatEvents_.reserve(3 * (players_.size() + npcs_.size()));

        ++tick_;
        restoreTrees();
        expireGroundItems(outcomes);
        advanceNpcLifecycle();
        advancePlayerLifecycle();
        processCommands(commands, outcomes);
        prepareMeleeApproaches(outcomes);
        advanceMovement(outcomes);
        advanceNpcMovement();
        advanceCombat(outcomes);
        advanceInteractions(outcomes);
        return outcomes;
    }

    void GameWorld::processCommands(std::vector<PlayerCommand>& commands, Outcomes& outcomes)
    {
        for (auto& command : commands) {
            const auto id = command.player;
            const auto player = players_.find(id);
            std::visit([&](auto& intent) {
                const auto sequence = intent.sequence;
                const auto code = [&] {
                    if (player == players_.end()) {
                        return OutcomeCode::UnknownPlayer;
                    }
                    auto& state = player->second;
                    if (sequence == 0) {
                        return OutcomeCode::InvalidSequence;
                    }
                    if (sequence <= state.lastCommandSequence) {
                        return OutcomeCode::Duplicate;
                    }
                    state.lastCommandSequence = sequence;
                    if (state.phase != LifePhase::Alive) {
                        return OutcomeCode::ActorDead;
                    }
                    using Intent = std::decay_t<decltype(intent)>;
                    if constexpr (std::is_same_v<Intent, WalkCommand>) {
                        finishInteraction(id, state, OutcomeCode::Replaced, outcomes);
                        return startWalk(state, intent);
                    } else if constexpr (std::is_same_v<Intent, ChopCommand>) {
                        return startChop(id, state, intent, outcomes);
                    } else if constexpr (std::is_same_v<Intent, DropCommand>) {
                        return drop(id, state, intent, outcomes);
                    } else if constexpr (std::is_same_v<Intent, TakeCommand>) {
                        return startTake(id, state, intent, outcomes);
                    } else if constexpr (std::is_same_v<Intent, EquipCommand>) {
                        return equip(id, state, intent, outcomes);
                    } else if constexpr (std::is_same_v<Intent, UnequipCommand>) {
                        return unequip(id, state, intent, outcomes);
                    } else if constexpr (std::is_same_v<Intent, AttackNpcCommand>) {
                        return startAttack(id, state, intent, outcomes);
                    } else {
                        return cancel(id, state, intent, outcomes);
                    }
                }();
                const auto relatedAction = code == OutcomeCode::AlreadyActive
                    ? player->second.interaction->sequence : CommandSequence{};
                outcomes.push_back({id, sequence, OutcomePhase::Receipt, code, relatedAction});
            }, command.intent);
        }
    }

    OutcomeCode GameWorld::startWalk(Player& player, WalkCommand& command)
    {
        player.lastWalkSequence = command.sequence;
        player.stepsTaken = 0;
        player.route.clear();
        player.outcome = WalkOutcome::Rejected;

        if (command.source != player.position || command.route.empty()) {
            return OutcomeCode::InvalidWalk;
        }

        auto previous = player.position;
        for (const auto& tile : command.route) {
            if (!world_.canMove(previous, tile)) {
                return OutcomeCode::InvalidWalk;
            }
            previous = tile;
        }

        player.route = std::move(command.route);
        player.outcome = WalkOutcome::Accepted;
        return OutcomeCode::Accepted;
    }

    OutcomeCode GameWorld::cancel(PlayerId id, Player& player, const CancelCommand& command,
                                  Outcomes& outcomes)
    {
        if (!player.interaction || player.interaction->sequence != command.interaction) {
            return OutcomeCode::TargetUnavailable;
        }
        finishInteraction(id, player, OutcomeCode::Cancelled, outcomes);
        return OutcomeCode::Accepted;
    }

    void GameWorld::finishInteraction(PlayerId id, Player& player, OutcomeCode code, Outcomes& outcomes)
    {
        if (player.interaction) {
            outcomes.push_back({id, player.interaction->sequence, OutcomePhase::Terminal, code});
            player.interaction.reset();
        }
    }

    void GameWorld::startApproach(Player& player, CommandSequence sequence, InteractionTarget target,
                                  Approach approach)
    {
        if (player.stepsTaken < player.route.size()) {
            player.route.clear();
            player.outcome = WalkOutcome::Interrupted;
        }
        player.interaction = Interaction{sequence, nextInteractionOrder_++, target, std::move(approach)};
    }

    void GameWorld::finishTargetInteractions(InteractionTarget target, Outcomes& outcomes)
    {
        for (auto& [id, player] : players_) {
            if (player.interaction && player.interaction->target == target) {
                finishInteraction(id, player, OutcomeCode::TargetUnavailable, outcomes);
            }
        }
    }

    void GameWorld::advanceMovement(Outcomes& outcomes)
    {
        for (auto& [id, player] : players_) {
            if (player.phase != LifePhase::Alive) {
                continue;
            }
            auto* approach = player.interaction ? std::get_if<Approach>(&player.interaction->action) : nullptr;
            if (player.interaction) {
                if (auto* melee = std::get_if<MeleeAction>(&player.interaction->action)) {
                    approach = &melee->approach;
                }
            }
            if (player.interaction && !approach) {
                continue;
            }
            auto& route = approach ? approach->route : player.route;
            auto& stepsTaken = approach ? approach->stepsTaken : player.stepsTaken;
            if (stepsTaken >= route.size()) {
                continue;
            }
            const auto& next = route[stepsTaken];
            if (!world_.canMove(player.position, next)) {
                if (approach) {
                    finishInteraction(id, player, OutcomeCode::InterruptedRoute, outcomes);
                } else {
                    route.clear();
                    player.outcome = WalkOutcome::Interrupted;
                }
                continue;
            }

            player.facing = world::facingForStep(next.x - player.position.x, next.y - player.position.y);
            player.position = next;
            ++stepsTaken;
        }
    }

    void GameWorld::advanceInteractions(Outcomes& outcomes)
    {
        std::vector<PlayerId> ordered;
        ordered.reserve(players_.size());
        for (const auto& [id, player] : players_) {
            if (player.interaction) {
                ordered.push_back(id);
            }
        }
        std::ranges::sort(ordered, {}, [this](PlayerId id) { return players_.at(id).interaction->order; });
        for (const auto id : ordered) {
            auto& player = players_.at(id);
            if (player.interaction) {
                if (std::holds_alternative<ObjectRef>(player.interaction->target)) {
                    advanceChop(id, player, outcomes);
                } else if (std::holds_alternative<GroundItemId>(player.interaction->target)) {
                    advanceTake(id, player, outcomes);
                }
            }
        }
    }

    bool GameWorld::walkable(const world::TilePosition& tile) const
    {
        const auto* region = world_.regionAt(tile);
        return region && !region->collision.blocked(tile);
    }

    std::optional<world::PathResult> GameWorld::findApproachPath(
        const world::TilePosition& source, const world::TilePosition& destination,
        std::optional<world::PathBounds> bounds) const
    {
        const auto distance = std::max(std::abs(source.x - destination.x),
                                       std::abs(source.y - destination.y));
        if (distance > content_.maxApproachSteps) {
            return std::nullopt;
        }
        auto path = pathfinder_.findPath(world_, source, destination, bounds);
        if (path.status == world::PathStatus::Success && path.steps <= content_.maxApproachSteps) {
            return path;
        }
        return std::nullopt;
    }

    std::uint32_t GameWorld::roll(std::uint32_t upperExclusive)
    {
        const auto value = random_(upperExclusive);
        if (value >= upperExclusive) {
            throw std::logic_error("Gameplay RNG returned a roll outside the requested range");
        }
        return value;
    }
}
