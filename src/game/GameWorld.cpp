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
            registerObject({spawn.placementKey, spawn.anchor, spawn.width, spawn.length}, spawn.tree);
        }
        for (const auto& spawn : content_.rockSpawns) {
            registerObject({spawn.placementKey, spawn.anchor, spawn.width, spawn.length}, spawn.rock);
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
        restoreResources();
        expireGroundItems(outcomes);
        advanceFireLifecycle();
        advanceNpcLifecycle();
        advancePlayerLifecycle();
        processCommands(commands, outcomes);
        prepareMeleeApproaches(outcomes);
        advanceMovement(outcomes);
        if (tick_ % content_.npcMovementInterval == 0) {
            advanceNpcMovement();
        }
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
                    } else if constexpr (std::is_same_v<Intent, MineCommand>) {
                        return startMine(id, state, intent, outcomes);
                    } else if constexpr (std::is_same_v<Intent, LightLogCommand>) {
                        return startLightLog(id, state, intent, outcomes);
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
            if (!tryStepPlayer(player, next)) {
                if (approach) {
                    finishInteraction(id, player, OutcomeCode::InterruptedRoute, outcomes);
                } else {
                    route.clear();
                    player.outcome = WalkOutcome::Interrupted;
                }
                continue;
            }

            ++stepsTaken;
        }
    }

    bool GameWorld::tryStepPlayer(Player& player, const world::TilePosition& destination)
    {
        if (!world_.canMove(player.position, destination)) {
            return false;
        }
        player.facing = world::facingForStep(destination.x - player.position.x, destination.y - player.position.y);
        player.position = destination;
        return true;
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
                if (const auto* ref = std::get_if<ObjectRef>(&player.interaction->target)) {
                    if (std::holds_alternative<TreeId>(objects_.at(ref->id).definition)) {
                        advanceChop(id, player, outcomes);
                    } else {
                        advanceMine(id, player, outcomes);
                    }
                } else if (std::holds_alternative<GroundItemId>(player.interaction->target)) {
                    advanceTake(id, player, outcomes);
                } else if (std::holds_alternative<LightLogAction>(player.interaction->action)) {
                    advanceLightLog(id, player, outcomes);
                }
            }
        }
    }

    void GameWorld::registerObject(ObjectPlacement placement, std::variant<TreeId, RockId> definition)
    {
        if (placement.width > world::World::RegionSize || placement.length > world::World::RegionSize ||
            !world_.regionAt(placement.anchor)) {
            throw std::invalid_argument("Invalid footprint for resource placement " + placement.placementKey);
        }
        for (int dx = 0; dx < placement.width; ++dx) {
            for (int dy = 0; dy < placement.length; ++dy) {
                const world::TilePosition tile{placement.anchor.x + dx, placement.anchor.y + dy,
                                               placement.anchor.plane};
                const auto* region = world_.regionAt(tile);
                if (!region || !region->collision.contains(tile) || !region->collision.blocked(tile)) {
                    throw std::invalid_argument("Resource footprint must be clipped for " + placement.placementKey);
                }
            }
        }
        if (objects_.size() == std::numeric_limits<std::uint32_t>::max()) {
            throw std::invalid_argument("World object ID limit exceeded");
        }
        const auto id = static_cast<WorldObjectId>(objects_.size() + 1);
        objects_.emplace(id, WorldObject{{id, 1}, std::move(placement), definition});
    }

    void GameWorld::depleteResource(PlayerId id, Player& player, WorldObject& object,
                                    std::uint64_t deadline, Outcomes& outcomes)
    {
        const auto depleted = object.ref;
        object.respawnTick = deadline;
        ++object.ref.revision;
        finishInteraction(id, player, OutcomeCode::Completed, outcomes);
        finishTargetInteractions(depleted, outcomes);
    }

    void GameWorld::restoreResources()
    {
        for (auto& [id, object] : objects_) {
            if (!object.ready() && object.respawnTick <= tick_) {
                object.respawnTick = 0;
                ++object.ref.revision;
            }
        }
    }

    std::optional<world::TilePosition> GameWorld::reachableObjectEdge(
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

    std::optional<Approach> GameWorld::planObjectApproach(const Player& player, const WorldObject& object) const
    {
        if (reachableObjectEdge(player.position, object)) {
            return Approach{};
        }

        std::optional<world::PathResult> best;
        const auto consider = [&](world::TilePosition candidate) {
            if (!reachableObjectEdge(candidate, object)) {
                return;
            }
            auto path = findApproachPath(player.position, candidate);
            if (path && (!best || path->steps < best->steps ||
                         (path->steps == best->steps && path->turns < best->turns))) {
                best = std::move(path);
            }
        };

        const auto& placement = object.placement;
        const auto& anchor = placement.anchor;
        for (int dx = 0; dx < placement.width; ++dx) {
            consider({anchor.x + dx, anchor.y + placement.length, anchor.plane});
        }
        for (int dy = 0; dy < placement.length; ++dy) {
            consider({anchor.x + placement.width, anchor.y + dy, anchor.plane});
        }
        for (int dx = 0; dx < placement.width; ++dx) {
            consider({anchor.x + dx, anchor.y - 1, anchor.plane});
        }
        for (int dy = 0; dy < placement.length; ++dy) {
            consider({anchor.x - 1, anchor.y + dy, anchor.plane});
        }

        if (best) {
            return Approach{std::move(best->tiles)};
        }
        return std::nullopt;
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

    bool GameWorld::rollSkillingSuccess(std::uint8_t level, std::uint16_t low, std::uint16_t high)
    {
        constexpr auto levelSpan = SkillBook::MaximumLevel - 1;
        const auto interpolated = (low * (SkillBook::MaximumLevel - level) +
            high * (level - 1) + levelSpan / 2) / levelSpan;
        constexpr std::uint32_t rollRange = 256;
        const auto threshold = std::min(rollRange, static_cast<std::uint32_t>(interpolated + 1));
        return roll(rollRange) < threshold;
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
