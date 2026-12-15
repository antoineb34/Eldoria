#include "Client.h"

#include "../OakwatchMelee.h"
#include "../OakwatchWoodcutting.h"
#include "GameplayInterfaceAdapter.h"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <utility>

#include "network/ClientSession.h"
#include "../StarterFiremaking.h"
#include "../StarterMining.h"

namespace eld::client
{
    namespace
    {
        eld::world::TilePosition tilePosition(const eld::protocol::Tile& tile)
        {
            return {tile.x, tile.y, tile.plane};
        }

        bool adjacent(const eld::world::TilePosition& from, const eld::world::TilePosition& to)
        {
            return from != to && from.plane == to.plane &&
                std::abs(from.x - to.x) <= 1 && std::abs(from.y - to.y) <= 1;
        }
    }

    void Client::reconcileServerPositions()
    {
        for (auto& message : server_.takeMessages()) {
            if (const auto* join = std::get_if<eld::protocol::WorldJoined>(&message)) {
                joined_ = *join;
            } else if (auto* tick = std::get_if<eld::protocol::GameplayTick>(&message)) {
                const bool resetPrediction = receiveCombat(*tick);
                confirmedGameplay_ = std::move(*tick);
                gameplayReceived_ = std::chrono::steady_clock::now();
                const auto update = toGameplayUpdate(*confirmedGameplay_, meleeEnabled(),
                    skillingEnabled() ? &skillingRequests_ : nullptr);
                applySnapshot(confirmedGameplay_->world,
                    update.player.activeInteraction.value_or(0), resetPrediction);
                applyGameplayUpdate(update);
                gameplaySceneDirty_ = true;
            } else {
                endOnlineSession(std::get<Disconnected>(message).reason);
                return;
            }
        }

        if (dispatchOnlineWalk()) {
            startOnlineStep();
        }
    }

    bool Client::meleeEnabled() const
    {
        return online_ && joined_ && hasMeleeContent(server_.compatibilityId());
    }

    bool Client::skillingEnabled() const
    {
        return online_ && joined_ && server_.compatibilityId() == protocol::SkillingDraftContentId;
    }

    const protocol::CombatPlayerState* Client::combatPlayer(std::uint32_t playerId) const
    {
        if (!meleeEnabled() || !confirmedGameplay_ || !confirmedGameplay_->combat) {
            return nullptr;
        }
        const auto& players = confirmedGameplay_->combat->players;
        const auto player = std::ranges::find(players, playerId, &protocol::CombatPlayerState::playerId);
        return player == players.end() ? nullptr : &*player;
    }

    std::optional<InterfacePoint> Client::combatActorDrawableAnchor(const protocol::CombatActorRef& actor) const
    {
        if (disconnected_ || !meleeEnabled() || !interfaceTransform_.valid()) {
            return std::nullopt;
        }
        const auto viewport = interfaceTransform_.drawable(interface_.layout().world);
        if (viewport.width != static_cast<int>(scene_.camera.viewportWidth) ||
            viewport.height != static_cast<int>(scene_.camera.viewportHeight)) {
            return std::nullopt;
        }

        std::optional<eld::math::Vec2> pixel;
        if (actor.kind == protocol::CombatActorKind::Npc) {
            pixel = worldScene_.npcViewportAnchor(scene_, actor.id, actor.generation);
        } else if (actor.kind == protocol::CombatActorKind::Player) {
            const auto* player = combatPlayer(actor.id);
            if (!player || player->generation != actor.generation ||
                player->phase == protocol::LifePhase::WaitingRespawn) {
                return std::nullopt;
            }
            if (actor.id == joined_->selfId && playerObjectIndex_ && player_.tile.plane == worldScene_.plane()) {
                pixel = worldScene_.actorViewportAnchor(scene_, *playerObjectIndex_);
            } else if (const auto remote = remotePlayers_.find(actor.id);
                       remote != remotePlayers_.end() && remote->second.to.plane == worldScene_.plane()) {
                pixel = worldScene_.actorViewportAnchor(scene_, remote->second.sceneSlot);
            }
        }
        if (!pixel) {
            return std::nullopt;
        }
        return InterfacePoint{viewport.x + pixel->x, viewport.y + pixel->y};
    }

    bool Client::canWalkOnline() const
    {
        const auto* self = joined_ ? combatPlayer(joined_->selfId) : nullptr;
        return !self || self->phase == protocol::LifePhase::Alive;
    }

    bool Client::currentNpc(NpcRef ref) const
    {
        if (!meleeEnabled() || !confirmedGameplay_ || !confirmedGameplay_->combat) {
            return false;
        }
        return std::ranges::any_of(confirmedGameplay_->combat->npcs, [ref](const auto& npc) {
            return npc.ref.id == ref.id && npc.ref.generation == ref.generation &&
                npc.phase == protocol::LifePhase::Alive;
        });
    }

    bool Client::receiveCombat(const protocol::GameplayTick& tick)
    {
        if (!meleeEnabled() || !tick.combat) {
            return false;
        }
        const auto previous = combatPlayer(joined_->selfId);
        const auto& players = tick.combat->players;
        const auto current = std::ranges::find(players, joined_->selfId, &protocol::CombatPlayerState::playerId);
        bool resetPrediction = previous && current != players.end() &&
            (previous->generation != current->generation || previous->phase != current->phase);

        for (const auto& event : tick.events) {
            if (const auto* receipt = std::get_if<protocol::CommandReceipt>(&event);
                receipt && receipt->outcome == protocol::OutcomeCode::ActorDead) {
                resetPrediction |= onlineMovement_.rejectPending(receipt->sequence);
            }
        }
        if (resetPrediction) {
            onlineMovement_.clearRoute();
            onlineMovement_.discardQueuedWalk();
            interface_.closeMenu();
        }

        std::erase_if(combatPoses_, [&players](const auto& entry) {
            const auto player = std::ranges::find(players, entry.first, &protocol::CombatPlayerState::playerId);
            return player == players.end() || player->generation != entry.second.generation;
        });
        const auto now = std::chrono::steady_clock::now();
        for (const auto& event : tick.combatEvents) {
            if (const auto* swing = std::get_if<protocol::MeleeSwing>(&event)) {
                const auto& attacker = swing->attacker;
                if (attacker.kind == protocol::CombatActorKind::Npc) {
                    npcSwings_.push_back({attacker.id, attacker.generation, swing->serial});
                } else if (swing->weaponItemId == app::oakwatch::melee::BronzeSword) {
                    combatPoses_.insert_or_assign(attacker.id,
                        CombatPose{attacker.generation, app::oakwatch::melee::SwordStab, now});
                }
            } else if (const auto* life = std::get_if<protocol::LifeChanged>(&event);
                       life && life->actor.kind == protocol::CombatActorKind::Player) {
                if (life->phase == protocol::LifePhase::Dying) {
                    combatPoses_.insert_or_assign(life->actor.id,
                        CombatPose{life->actor.generation, app::oakwatch::melee::PlayerDeath, now});
                } else {
                    combatPoses_.erase(life->actor.id);
                }
            }
        }
        return resetPrediction;
    }

    void Client::presentGameplayScene()
    {
        gameplaySceneDirty_ = false;
        if (!online_) {
            return;
        }
        std::vector<ConfirmedTree> trees;
        std::vector<VisibleGroundPile> piles;
        std::vector<VisibleFire> fires;
        if (confirmedGameplay_) {
            trees.reserve(confirmedGameplay_->objects.size());
            for (const auto& object : confirmedGameplay_->objects) {
                trees.push_back({
                    {object.ref.id, object.ref.revision}, object.placementKey,
                    tilePosition(object.anchor), object.stage == eld::protocol::ObjectStage::Depleted,
                });
            }
            if (skillingEnabled() && confirmedGameplay_->skilling) {
                for (const auto& state : confirmedGameplay_->skilling->rocks) {
                    if (const auto rock = copperRockTarget(state)) {
                        trees.push_back({{rock->object.id, rock->object.revision}, state.placementKey,
                                         tilePosition(state.anchor), !rock->ready});
                    }
                }
            }
            piles.reserve(confirmedGameplay_->groundItems.size());
            for (const auto& pile : confirmedGameplay_->groundItems) {
                piles.push_back({pile.groundItemId, pile.stack.itemId, pile.stack.quantity, tilePosition(pile.tile)});
            }
        }
        worldScene_.presentConfirmed(trees, piles, assets_.items, world_, sceneOrigin_, scene_);
        if (skillingEnabled() && confirmedGameplay_ && confirmedGameplay_->skilling) {
            for (const auto& fire : confirmedGameplay_->skilling->fires) {
                fires.push_back({fire.id, tilePosition(fire.tile)});
            }
        }
        worldScene_.presentFires(fires, app::starter::FireLocation, world_, sceneOrigin_, scene_);
        if (meleeEnabled() && confirmedGameplay_ && confirmedGameplay_->combat) {
            std::vector<ConfirmedNpc> npcs;
            for (const auto& npc : confirmedGameplay_->combat->npcs) {
                if (const auto id = nativeNpc(npc.definitionId);
                    id && npc.phase != protocol::LifePhase::WaitingRespawn) {
                    npcs.push_back({npc.ref.id, npc.ref.generation, *id, tilePosition(npc.tile),
                                    static_cast<FacingDirection>(npc.facing),
                                    npc.phase == protocol::LifePhase::Dying});
                }
            }
            worldScene_.presentNpcs(npcs, npcSwings_, assets_.npcs, assets_.sequences,
                                   world_, sceneOrigin_, scene_, joined_->tickMilliseconds);
            npcSwings_.clear();
        }
        auto minimapScenery = worldScene_.minimapScenery();
        if (minimapScenery != minimapScenery_) {
            minimapScenery_ = std::move(minimapScenery);
            invalidateMinimapMap();
        }
    }

    std::optional<WorldTarget> Client::pickGameplayTarget(
        const WorldScene& worldScene, const eld::render::RenderScene& scene, InterfacePoint pixel
    ) const {
        if (!confirmedGameplay_) {
            return std::nullopt;
        }
        const auto target = worldScene.pickTarget(scene, pixel.x, pixel.y);
        if (!target) {
            return std::nullopt;
        }
        if (const auto* pile = std::get_if<PickedGroundPile>(&*target)) {
            return PileTarget{pile->id, nativeGameplayItem(pile->itemId, meleeEnabled(), skillingEnabled())};
        }
        if (const auto* npc = std::get_if<PickedNpc>(&*target)) {
            const NpcRef ref{npc->id, npc->generation};
            if (currentNpc(ref)) {
                return NpcTarget{ref, npc->cacheDefinition};
            }
        }
        if (const auto* tree = std::get_if<WorldObjectRef>(&*target)) {
            if (skillingEnabled() && confirmedGameplay_->skilling) {
                if (const auto rock = pickConfirmedRock(*confirmedGameplay_->skilling, {tree->id, tree->revision})) {
                    return *rock;
                }
            }
            const auto object = std::ranges::find_if(confirmedGameplay_->objects, [tree](const auto& object) {
                return object.ref.id == tree->id && object.ref.revision == tree->revision;
            });
            if (object != confirmedGameplay_->objects.end()) {
                const bool ready = object->stage == eld::protocol::ObjectStage::Ready;
                return LocationTarget{{tree->id, tree->revision},
                    ready ? eld::app::oakwatch::ReadyLocation : eld::app::oakwatch::StumpLocation, ready};
            }
        }
        return std::nullopt;
    }

    void Client::prepareSkillingPlayerModels(const eld::model::ModelData& body)
    {
        using namespace app::starter;
        const auto prepare = [&](auto item, std::uint16_t sequence) {
            const auto id = static_cast<std::uint16_t>(item);
            const auto tool = assets_.items.find(id);
            if (!tool || !woodcutting_.prepareSequence(id, *tool, sequence, body, assets_.models,
                                                       assets_.sequences, modelSystem_)) {
                throw std::runtime_error("Missing native skilling pose for item " + std::to_string(id));
            }
        };
        prepare(BronzePickaxe, BronzeMiningSequence);
        prepare(Tinderbox, LightLogSequence);

        const auto& fire = assets_.locations.data(FireLocation);
        if (fire.animationId != FireLocationSequence || fire.models.size() != 1) {
            return;
        }
        const auto& mesh = assets_.models.get(fire.models.front().id);
        try {
            woodcutting_.prepareModelSequence(FireLocation, FireLocationSequence, mesh,
                                              assets_.sequences, modelSystem_);
        } catch (const std::runtime_error& error) {
            std::cerr << "Native fire animation unavailable: " << error.what() << '\n';
        }
    }

    std::uint32_t Client::elapsedGameplayTick() const
    {
        const auto elapsed = std::min(std::chrono::steady_clock::now() - gameplayReceived_,
            std::chrono::duration_cast<std::chrono::steady_clock::duration>(
                std::chrono::milliseconds(joined_->tickMilliseconds)));
        return static_cast<std::uint32_t>(std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count());
    }

    void Client::updateFireAnimation()
    {
        if (!skillingEnabled() || !confirmedGameplay_ || !confirmedGameplay_->skilling) {
            return;
        }
        const auto& tick = *confirmedGameplay_;
        const auto elapsed = elapsedGameplayTick();
        for (const auto& fire : tick.skilling->fires) {
            const auto frame = woodcutting_.sample(eld::graphics::ConfirmedChopPose{
                fire.id, app::starter::FireLocation, fire.startTick, FacingDirection::South},
                tick.world.tick, joined_->tickMilliseconds, elapsed);
            if (frame) {
                worldScene_.setFireFrame(fire.id, fire.tile.plane, frame->model, scene_);
            }
        }
    }

    std::optional<eld::graphics::ChopFrame> Client::chopFrame(std::uint32_t playerId) const
    {
        if (!confirmedGameplay_ || !joined_) {
            return std::nullopt;
        }
        const auto& tick = *confirmedGameplay_;
        const auto player = std::ranges::find(tick.world.players, playerId,
                                             &eld::protocol::PlayerState::playerId);
        if (player == tick.world.players.end()) {
            return std::nullopt;
        }
        const auto elapsed = elapsedGameplayTick();
        const auto sample = [&](std::uint32_t action, std::uint32_t item, std::uint32_t startTick) {
            return woodcutting_.sample(eld::graphics::ConfirmedChopPose{
                action, item, startTick, static_cast<FacingDirection>(player->facing)},
                tick.world.tick, joined_->tickMilliseconds, elapsed);
        };
        if (skillingEnabled() && tick.skilling) {
            const auto owner = std::ranges::find(tick.world.players, joined_->selfId,
                                                 &protocol::PlayerState::playerId);
            if (owner == tick.world.players.end() || player->tile.plane != owner->tile.plane) {
                return std::nullopt;
            }
            const auto work = std::ranges::find(tick.skilling->poses, playerId, &protocol::WorkPose::playerId);
            if (work == tick.skilling->poses.end()) {
                return std::nullopt;
            }
            using namespace app::starter;
            const auto item = work->kind == protocol::WorkKind::Mine ? BronzePickaxe : Tinderbox;
            if (work->toolItemId != static_cast<std::uint32_t>(item)) {
                return std::nullopt;
            }
            return sample(work->actionSequence, work->toolItemId, work->poseStartTick);
        }
        const auto pose = std::ranges::find(tick.actors.entries, playerId, &protocol::ActorPose::playerId);
        if (pose == tick.actors.entries.end() || !pose->chop) {
            return std::nullopt;
        }
        const auto& chop = *pose->chop;
        return sample(chop.actionSequence, chop.axeItemId, chop.startTick);
    }

    std::optional<eld::graphics::ChopFrame> Client::meleeFrame(std::uint32_t playerId, bool walking) const
    {
        using namespace app::oakwatch::melee;
        const auto* actor = combatPlayer(playerId);
        if (!actor) {
            return std::nullopt;
        }
        const auto position = std::ranges::find(confirmedGameplay_->world.players, playerId,
                                               &protocol::PlayerState::playerId);
        if (position == confirmedGameplay_->world.players.end()) {
            return std::nullopt;
        }

        const auto now = std::chrono::steady_clock::now();
        const auto facing = walking && playerId == joined_->selfId
            ? player_.facing : static_cast<FacingDirection>(position->facing);
        const auto sample = [this, facing](std::uint32_t weapon, std::uint16_t sequence,
                                          std::uint64_t elapsed, bool loop, bool hold)
            -> std::optional<eld::graphics::ChopFrame> {
            const auto found = meleeAnimations_.find({weapon, sequence});
            if (found == meleeAnimations_.end()) {
                return std::nullopt;
            }
            const auto& frames = found->second;
            const auto end = frames.back().endMilliseconds;
            if (loop) {
                elapsed %= end;
            } else if (elapsed >= end) {
                if (!hold) {
                    return std::nullopt;
                }
                elapsed = end - 1;
            }
            const auto frame = std::ranges::upper_bound(frames, elapsed, {}, &MeleeFrame::endMilliseconds);
            return eld::graphics::ChopFrame{frame->model, frame->groundOffset, facing};
        };

        const auto milliseconds = [](auto duration) {
            return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(duration).count());
        };
        const auto pose = combatPoses_.find(playerId);
        const bool hasPose = pose != combatPoses_.end() && pose->second.generation == actor->generation;
        if (actor->phase == protocol::LifePhase::Dying) {
            return sample(actor->weaponItemId, PlayerDeath, hasPose ? milliseconds(now - pose->second.started)
                                                                 : std::numeric_limits<std::uint64_t>::max(),
                          false, true);
        }
        if (actor->weaponItemId != BronzeSword) {
            return std::nullopt;
        }
        if (!walking && hasPose && pose->second.sequence == SwordStab) {
            if (const auto frame = sample(BronzeSword, SwordStab, milliseconds(now - pose->second.started),
                                          false, false)) {
                return frame;
            }
        }
        return sample(BronzeSword, walking ? PlayerWalkSequence : PlayerIdleSequence,
                      milliseconds(now.time_since_epoch()), true, false);
    }

    void Client::applySnapshot(const eld::protocol::WorldSnapshot& snapshot,
                               std::uint32_t interactionSequence, bool resetPrediction)
    {
        const auto self = std::ranges::find(
            snapshot.players, joined_->selfId, &eld::protocol::PlayerState::playerId);
        const auto tile = tilePosition(self->tile);
        const auto previous = onlineMovement_.position();
        const auto correction = onlineMovement_.apply(snapshot, tile, interactionSequence);

        if (!previous) {
            buildWorld(tile);
            const auto& object = scene_.objects.at(*playerObjectIndex_);
            remoteFallbackModel_ = object.model;
            remoteFallbackGroundOffset_ = playerGroundOffset_;
            std::cout << "online | joined as player " << joined_->selfId << std::endl;
        }

        if (!previous || resetPrediction || pendingCorrection_ || correction != OnlineMovement::Correction::None) {
            pendingCorrection_ = *self;
            correctLocalPlayer();
        } else if (*previous != tile) {
            const bool headedToTile = playerController_.moving() &&
                playerController_.destinationTile() == tile;
            if (!headedToTile && (playerController_.moving() || player_.tile != tile)) {
                if (!playerController_.moving() && player_.tile == *previous &&
                    adjacent(*previous, tile) &&
                    playerController_.moveBy(tile.x - previous->x, tile.y - previous->y)) {
                    setPlayerWalking(true);
                } else {
                    pendingCorrection_ = *self;
                    correctLocalPlayer();
                }
            }
        }

        const auto previousRemoteCount = remotePlayers_.size();
        updateRemoteRoster(snapshot.players);
        if (correction != OnlineMovement::Correction::None) {
            std::cout << "online | movement corrected | player=" << joined_->selfId
                      << " | sequence=" << snapshot.lastWalkSequence
                      << " | tile=" << tile.x << ',' << tile.y << std::endl;
            setOnlineTitle(correction == OnlineMovement::Correction::Rejected
                ? "Walk rejected - position corrected" : "Position corrected");
        } else if (!previous || previousRemoteCount != remotePlayers_.size() || *previous != tile) {
            setOnlineTitle({});
        }
    }

    void Client::correctLocalPlayer()
    {
        if (!pendingCorrection_) {
            return;
        }
        if (!playerController_.correctTo(tilePosition(pendingCorrection_->tile))) {
            scene_.objects.at(*playerObjectIndex_).visible = false;
            return;
        }
        player_.facing = static_cast<FacingDirection>(pendingCorrection_->facing);
        pendingCorrection_.reset();
        setPlayerWalking(false);
        syncPlayerRenderObject();
    }

    void Client::submitOnlineWalk(OnlineMovement::WalkIntent intent)
    {
        if (disconnected_ || !onlineMovement_.position() || pendingCorrection_ || !canWalkOnline()) {
            return;
        }
        onlineMovement_.queueWalk(intent);
        if (dispatchOnlineWalk()) {
            startOnlineStep();
        }
    }

    bool Client::dispatchOnlineWalk()
    {
        if (disconnected_ || pendingCorrection_ || !canWalkOnline()) {
            return false;
        }
        const auto intent = onlineMovement_.takeReadyWalk(player_.tile, playerController_.moving());
        if (!intent) {
            return false;
        }

        const auto source = *onlineMovement_.position();
        std::vector<eld::world::TilePosition> route;
        if (intent->adjacentOnly) {
            if (!world_.canMove(source, intent->destination)) {
                return false;
            }
            route.push_back(intent->destination);
        } else {
            auto path = pathfinder_.findPath(world_, source, intent->destination);
            if (path.status != eld::world::PathStatus::Success) {
                return false;
            }
            route = std::move(path.tiles);
        }

        auto request = onlineMovement_.request(route);
        if (!request) {
            return false;
        }
        const auto sequence = server_.sendGameplay(std::move(*request));
        if (!sequence) {
            endOnlineSession("could not send movement");
            return false;
        }
        if (skillingEnabled()) {
            skillingRequests_.requests.emplace(*sequence, SkillingRequests::Request{});
        }
        onlineMovement_.predict(*sequence, std::move(route));
        return true;
    }

    bool Client::startOnlineStep()
    {
        if (pendingCorrection_ || !canWalkOnline() || playerController_.moving()
            || onlineMovement_.position() != player_.tile
            || (confirmedGameplay_ && confirmedGameplay_->owner.action.sequence != 0)
            || (skillingEnabled() && skillingRequests_.active)) {
            return false;
        }
        if (const auto next = onlineMovement_.nextStep();
            next && playerController_.moveBy(next->x - player_.tile.x, next->y - player_.tile.y)) {
            setPlayerWalking(true);
            syncPlayerRenderObject();
            return true;
        }
        return false;
    }

    void Client::updateRemoteRoster(const std::vector<eld::protocol::PlayerState>& players)
    {
        std::erase_if(remotePlayers_, [this, &players](const auto& entry) {
            if (std::ranges::find(players, entry.first, &eld::protocol::PlayerState::playerId) !=
                players.end()) {
                return false;
            }
            const auto slot = entry.second.sceneSlot;
            scene_.objects[slot].visible = false;
            freeRemoteSlots_.push_back(slot);
            std::cout << "online | remote left | id=" << entry.first << std::endl;
            return true;
        });

        for (const auto& player : players) {
            if (player.playerId == joined_->selfId) {
                continue;
            }
            const auto tile = tilePosition(player.tile);
            auto [where, added] = remotePlayers_.try_emplace(player.playerId);
            auto& remote = where->second;
            remote.facing = static_cast<FacingDirection>(player.facing);
            if (added) {
                const auto& local = scene_.objects.at(*playerObjectIndex_);
                eld::render::RenderObject object;
                object.transform.scale = local.transform.scale;
                object.visible = false;
                if (freeRemoteSlots_.empty()) {
                    remote.sceneSlot = scene_.objects.size();
                    scene_.objects.push_back(object);
                } else {
                    remote.sceneSlot = freeRemoteSlots_.back();
                    freeRemoteSlots_.pop_back();
                    scene_.objects[remote.sceneSlot] = object;
                }
                remote.from = tile;
                remote.to = tile;
                std::cout << "online | remote joined | id=" << player.playerId << std::endl;
            } else if (tile != remote.to) {
                remote.from = adjacent(remote.to, tile) ? remote.to : tile;
                remote.to = tile;
                remote.elapsed = 0.0f;
            }
        }
    }

    void Client::updateRemotePlayers(float dt)
    {
        for (auto& [id, remote] : remotePlayers_) {
            const float interval = joined_->tickMilliseconds / 1000.0f;
            remote.elapsed = std::min(remote.elapsed + dt, interval);
            const float progress = remote.elapsed / interval;
            const bool walking = remote.from != remote.to && progress < 1.0f;
            auto& object = scene_.objects[remote.sceneSlot];
            if (const auto* actor = combatPlayer(id); actor && actor->phase == protocol::LifePhase::WaitingRespawn) {
                object.visible = false;
                continue;
            }
            if (!walking) {
                if (const auto frame = chopFrame(id)) {
                    object.model = frame->model;
                    const Player pose{remote.to, {0.5f, 0.5f}, frame->facing};
                    object.visible = placePlayerObject(pose, frame->groundOffset, object);
                    continue;
                }
            }
            if (!remote.animation.sequence() || walking != remote.walking) {
                remote.walking = walking;
                const auto sequence = walking ? PlayerWalkSequence : PlayerIdleSequence;
                const auto& models = walking ? playerWalkAnimationModels_ : playerAnimationModels_;
                if (models.empty()) {
                    remote.animation.clear();
                } else {
                    remote.animation.setSequence(assets_.sequences.resource(sequence));
                    remote.animation.play();
                }
                remote.animationRemainder = 0.0;
            }

            object.model = remoteFallbackModel_;
            float offset = remoteFallbackGroundOffset_;
            const auto& models = walking ? playerWalkAnimationModels_ : playerAnimationModels_;
            const auto& offsets = walking
                ? playerWalkAnimationGroundOffsets_ : playerAnimationGroundOffsets_;
            if (!models.empty()) {
                remote.animationRemainder += dt * 1000.0;
                const auto milliseconds = static_cast<std::uint64_t>(remote.animationRemainder);
                remote.animationRemainder -= milliseconds;
                remote.animation.update(milliseconds);
                const auto frame = std::min(remote.animation.frameIndex(), models.size() - 1);
                object.model = models[frame];
                offset = offsets[frame];
            }

            const float x = std::lerp(float(remote.from.x), float(remote.to.x), progress) + 0.5f;
            const float y = std::lerp(float(remote.from.y), float(remote.to.y), progress) + 0.5f;
            const auto tileX = static_cast<int>(std::floor(x));
            const auto tileY = static_cast<int>(std::floor(y));
            Player pose{{tileX, tileY, remote.to.plane}, {x - tileX, y - tileY}, remote.facing};
            if (const auto frame = meleeFrame(id, walking)) {
                object.model = frame->model;
                offset = frame->groundOffset;
                pose.facing = frame->facing;
            }
            object.visible = placePlayerObject(pose, offset, object);
        }
    }

    void Client::endOnlineSession(const std::string& reason)
    {
        if (disconnected_) {
            return;
        }
        server_.stop();
        disconnected_ = true;
        interface_.reset();
        interface_.message(reason);
        onlineMovement_.discardQueuedWalk();
        pendingCorrection_.reset();
        confirmedGameplay_.reset();
        skillingRequests_ = {};
        combatPoses_.clear();
        npcSwings_.clear();
        worldScene_.clearNpcs(scene_);
        onlineMovement_.clearRoute();
        gameplaySceneDirty_ = true;
        updateRemoteRoster({});
        if (playerObjectIndex_) {
            scene_.objects[*playerObjectIndex_].visible = false;
        }
        std::cout << "online | disconnected | " << reason << std::endl;
        setOnlineTitle("Disconnected - " + reason);
    }

    void Client::setOnlineTitle(const std::string& status)
    {
        auto title = windowTitle_;
        if (joined_) {
            title += " | Player " + std::to_string(joined_->selfId);
            title += " | " + std::to_string(remotePlayers_.size()) + " remote";
        }
        if (!status.empty()) {
            title += " | " + status;
        }
        SDL_SetWindowTitle(sdl_.window(), title.c_str());
    }
}
