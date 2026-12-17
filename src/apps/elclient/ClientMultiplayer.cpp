#include "Client.h"
#include "protocol/GameplayTiming.h"

#include "GameplayInterfaceAdapter.h"
#include "PlayerWorkPose.h"

#include <algorithm>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <utility>

#include "network/ClientSession.h"
#include "world/region/RegionLoader.h"

namespace eld::client
{
    namespace
    {
        eld::world::TilePosition tilePosition(const eld::protocol::Tile& tile)
        {
            return {tile.x, tile.y, tile.plane};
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
                const auto update = toGameplayUpdate(*confirmedGameplay_, project_,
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

        dispatchOnlineWalk();
        startOnlineStep();
        if (!playerController_.moving()) {
            setPlayerWalking(false);
        }
    }

    bool Client::meleeEnabled() const
    {
        return online_ && joined_ && project_.melee.has_value();
    }

    bool Client::skillingEnabled() const
    {
        return online_ && joined_ && project_.skilling.has_value();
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
                       remote != remotePlayers_.end() && remote->second.movement.plane() == worldScene_.plane()) {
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
                } else if (swing->weaponItemId == project_.melee->weapon) {
                    combatPoses_.insert_or_assign(attacker.id,
                        CombatPose{attacker.generation, project_.melee->attack, now});
                }
            } else if (const auto* life = std::get_if<protocol::LifeChanged>(&event);
                       life && life->actor.kind == protocol::CombatActorKind::Player) {
                if (life->phase == protocol::LifePhase::Dying) {
                    combatPoses_.insert_or_assign(life->actor.id,
                        CombatPose{life->actor.generation, project_.melee->death, now});
                } else {
                    combatPoses_.erase(life->actor.id);
                }
            }
        }
        return resetPrediction;
    }

    void Client::bindGameplayScene()
    {
        std::vector<TreeSceneBinding> bindings;
        std::vector<GroundItemSceneBinding> piles;
        if (online_) {
            std::map<std::uint16_t, eld::world::Region> unloaded;
            for (const auto& placement : project_.placements) {
                const auto* region = world_.regionAt(placement.tile);
                if (!region) {
                    const auto id = *eld::world::World::regionId(eld::world::World::regionCoordAt(placement.tile));
                    auto entry = unloaded.find(id);
                    if (entry == unloaded.end()) {
                        const eld::world::RegionLoader loader(assets_.regions, assets_.locations);
                        entry = unloaded.emplace(id, loader.load(*assets_.regions.read(id))).first;
                    }
                    region = &entry->second;
                }
                const auto ordinal = app::content::placementOrdinal(placement, *region);
                bindings.push_back({placement.key, {region->id, ordinal}, placement.tile,
                                    placement.ready, assets_.locations.read(placement.depleted)});
            }
            for (const auto& item : project_.items) {
                if (item.groundModel) piles.push_back({item.item, item.nativeItem});
            }
        }
        worldScene_.setTreeBindings(std::move(bindings));
        worldScene_.setGroundItemBindings(piles);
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
                    if (const auto rock = configuredRockTarget(project_, state)) {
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
        if (!fires.empty() && !fireDefinition_) {
            fireDefinition_ = assets_.locations.read(project_.skilling->fireLocation);
        }
        worldScene_.presentFires(fires, fireDefinition_, world_, sceneOrigin_, scene_);
        if (meleeEnabled() && confirmedGameplay_ && confirmedGameplay_->combat) {
            std::vector<ConfirmedNpc> npcs;
            for (const auto& npc : confirmedGameplay_->combat->npcs) {
                if (const auto* binding = project_.npc(npc.definitionId);
                    binding && npc.phase != protocol::LifePhase::WaitingRespawn) {
                    const auto id = binding->nativeNpc;
                    ConfirmedNpc state{npc.ref.id, npc.ref.generation, id, tilePosition(npc.tile),
                                       static_cast<FacingDirection>(npc.facing),
                                       npc.phase == protocol::LifePhase::Dying, {}, {}, binding->attack, binding->death};
                    state.definition = worldScene_.npcDefinition(state.id, state.generation, id);
                    if (!state.definition) {
                        try {
                            state.definition = assets_.npcs.find(id);
                        } catch (const std::exception&) {
                            state.definition.reset();
                            state.definitionError = std::current_exception();
                        }
                    }
                    npcs.push_back(std::move(state));
                }
            }
            worldScene_.presentNpcs(npcs, npcSwings_, animations_,
                                   world_, sceneOrigin_, scene_, app::ClassicGameplayTick.count());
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
            return PileTarget{pile->id, nativeGameplayItem(project_, pile->itemId)};
        }
        if (const auto* npc = std::get_if<PickedNpc>(&*target)) {
            const NpcRef ref{npc->id, npc->generation};
            if (currentNpc(ref)) {
                return NpcTarget{ref, npc->cacheDefinition, npc->definition};
            }
        }
        if (const auto* tree = std::get_if<WorldObjectRef>(&*target)) {
            if (skillingEnabled() && confirmedGameplay_->skilling) {
                if (auto rock = pickConfirmedRock(project_, *confirmedGameplay_->skilling, {tree->id, tree->revision})) {
                    rock->definition = worldScene.sceneryDefinition(*tree);
                    return *rock;
                }
            }
            const auto object = std::ranges::find_if(confirmedGameplay_->objects, [tree](const auto& object) {
                return object.ref.id == tree->id && object.ref.revision == tree->revision;
            });
            if (object != confirmedGameplay_->objects.end()) {
                const bool ready = object->stage == eld::protocol::ObjectStage::Ready;
                if (const auto* binding = project_.placement(object->placementKey)) {
                    return LocationTarget{{tree->id, tree->revision}, ready ? binding->ready : binding->depleted,
                                          ready, worldScene.sceneryDefinition(*tree)};
                }
            }
        }
        return std::nullopt;
    }

    void Client::prepareSkillingPlayerModels(const eld::assets::model::Model& body)
    {
        const auto& skilling = *project_.skilling;
        const auto prepare = [&](std::uint32_t item, std::uint16_t sequence) {
            const auto id = project_.item(item)->nativeItem;
            const auto tool = assets_.items.find(id);
            if (!tool || !actionPresentation_.prepareWornSequence(item, *tool, sequence, body, assets_.models,
                                                       animations_, modelLibrary_)) {
                throw std::runtime_error("Missing native skilling pose for item " + std::to_string(id));
            }
        };
        prepare(skilling.miningTool, skilling.miningSequence);
        prepare(skilling.ignitionTool, skilling.ignitionSequence);

        if (!fireDefinition_) {
            fireDefinition_ = assets_.locations.read(skilling.fireLocation);
        }
        const auto& fire = *fireDefinition_;
        if (fire.animationId != skilling.fireSequence || fire.models.size() != 1) {
            return;
        }
        const auto mesh = assets_.models.read(fire.models.front().id);
        try {
            actionPresentation_.prepareModelSequence(skilling.fireLocation, skilling.fireSequence, *mesh,
                                              animations_, modelLibrary_);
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
            const auto frame = actionPresentation_.sample(eld::client::ConfirmedActionPose{
                fire.id, project_.skilling->fireLocation, fire.startTick, FacingDirection::South},
                tick.world.tick, joined_->tickMilliseconds, elapsed);
            if (frame) {
                worldScene_.setFireFrame(fire.id, fire.tile.plane, frame->model, scene_);
            }
        }
    }

    std::optional<eld::client::PlayerActionFrame> Client::workFrame(std::uint32_t playerId) const
    {
        if (!confirmedGameplay_ || !joined_) {
            return std::nullopt;
        }
        const auto& tick = *confirmedGameplay_;
        return actionPresentation_.sample(confirmedPlayerWorkPose(tick, playerId, project_.skilling ? &*project_.skilling : nullptr), tick.world.tick,
                                  joined_->tickMilliseconds, elapsedGameplayTick());
    }

    std::optional<eld::client::PlayerActionFrame> Client::meleeFrame(std::uint32_t playerId, bool walking) const
    {
        const auto* actor = combatPlayer(playerId);
        if (!actor) {
            return std::nullopt;
        }
        const auto& melee = *project_.melee;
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
            -> std::optional<eld::client::PlayerActionFrame> {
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
            return eld::client::PlayerActionFrame{frame->model, frame->groundOffset, facing};
        };

        const auto milliseconds = [](auto duration) {
            return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(duration).count());
        };
        const auto pose = combatPoses_.find(playerId);
        const bool hasPose = pose != combatPoses_.end() && pose->second.generation == actor->generation;
        if (actor->phase == protocol::LifePhase::Dying) {
            return sample(actor->weaponItemId, melee.death, hasPose ? milliseconds(now - pose->second.started)
                                                                 : std::numeric_limits<std::uint64_t>::max(),
                          false, true);
        }
        if (actor->weaponItemId != melee.weapon) {
            return std::nullopt;
        }
        if (!walking && hasPose && pose->second.sequence == melee.attack) {
            if (const auto frame = sample(melee.weapon, melee.attack, milliseconds(now - pose->second.started),
                                          false, false)) {
                return frame;
            }
        }
        const bool hasRunAnimation = !playerRunAnimationModels_.empty();
        const auto sequence = !walking ? project_.movement.idle
            : hasRunAnimation ? project_.movement.run : project_.movement.walk;
        const auto elapsed = milliseconds(now.time_since_epoch()) * (walking && !hasRunAnimation ? 2 : 1);
        return sample(melee.weapon, sequence, elapsed, true, false);
    }

    void Client::applySnapshot(const eld::protocol::WorldSnapshot& snapshot,
                               std::uint32_t interactionSequence, bool resetPrediction)
    {
        const auto self = std::ranges::find(
            snapshot.players, joined_->selfId, &eld::protocol::PlayerState::playerId);
        const auto tile = tilePosition(self->tile);
        const auto previous = onlineMovement_.position();
        const auto result = onlineMovement_.apply(snapshot, tile, interactionSequence);

        if (!previous) {
            buildWorld(tile);
            const auto& object = scene_.objects.at(*playerObjectIndex_);
            remoteFallbackModel_ = object.model;
            remoteFallbackGroundOffset_ = playerGroundOffset_;
            std::cout << "online | joined as player " << joined_->selfId << std::endl;
        }

        if (!previous || resetPrediction || pendingCorrection_ || result.resetPosition) {
            onlineMovement_.resetPlayback();
            pendingCorrection_ = *self;
            correctLocalPlayer();
        }

        const auto previousRemoteCount = remotePlayers_.size();
        updateRemoteRoster(snapshot.players);
        if (result.correction != OnlineMovement::Correction::None) {
            std::cout << (result.resetPosition ? "online | movement corrected | player="
                                               : "online | walk ended | player=") << joined_->selfId
                      << " | sequence=" << snapshot.lastWalkSequence
                      << " | tile=" << tile.x << ',' << tile.y << std::endl;
            if (result.resetPosition) {
                setOnlineTitle(result.correction == OnlineMovement::Correction::Rejected
                    ? "Walk rejected - position corrected" : "Position corrected");
            } else {
                setOnlineTitle(result.correction == OnlineMovement::Correction::Rejected ? "Walk rejected" : "Walk interrupted");
            }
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

    bool Client::startOnlineStep(bool allowPrediction)
    {
        if (disconnected_ || pendingCorrection_ || !canWalkOnline() || playerController_.moving()) {
            return false;
        }
        const bool interactionActive = (confirmedGameplay_ && confirmedGameplay_->owner.action.sequence != 0) ||
            (skillingEnabled() && skillingRequests_.active);
        if (onlineMovement_.startStep(playerController_, player_.tile, allowPrediction && !interactionActive)) {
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
            scene_.objects[slot] = {.visible = false};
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
            const auto* actor = combatPlayer(player.playerId);
            const auto generation = actor ? actor->generation : 0;
            if (added || remote.generation != generation || (actor && actor->phase != protocol::LifePhase::Alive)) {
                remote.movement.reset(tile);
            } else {
                remote.movement.confirm(tile);
            }
            remote.generation = generation;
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
                std::cout << "online | remote joined | id=" << player.playerId << std::endl;
            }
        }
    }

    void Client::updateRemotePlayers(float dt)
    {
        const bool hasRunAnimation = !playerRunAnimationModels_.empty();
        for (auto& [id, remote] : remotePlayers_) {
            const float interval = joined_->tickMilliseconds / 1000.0f;
            const bool walking = remote.movement.moving();
            auto pose = remote.movement.pose(interval, remote.facing);
            auto& object = scene_.objects[remote.sceneSlot];
            if (const auto* actor = combatPlayer(id); actor && actor->phase == protocol::LifePhase::WaitingRespawn) {
                object.visible = false;
                continue;
            }
            if (!walking) {
                if (const auto frame = workFrame(id)) {
                    object.model = frame->model;
                    pose.facing = frame->facing;
                    object.visible = placePlayerObject(pose, frame->groundOffset, object);
                    continue;
                }
            }
            const auto& models = !walking ? playerAnimationModels_
                : hasRunAnimation ? playerRunAnimationModels_ : playerWalkAnimationModels_;
            const auto& offsets = !walking ? playerAnimationGroundOffsets_
                : hasRunAnimation ? playerRunAnimationGroundOffsets_ : playerWalkAnimationGroundOffsets_;
            if (!remote.animation.animation() || walking != remote.walking) {
                remote.walking = walking;
                const auto sequence = !walking ? project_.movement.idle
                    : hasRunAnimation ? project_.movement.run : project_.movement.walk;
                if (models.empty()) {
                    remote.animation.clear();
                } else {
                    remote.animation.setAnimation(animations_.get(sequence));
                    remote.animation.play();
                }
                remote.animationRemainder = 0.0;
            }

            object.model = remoteFallbackModel_;
            float offset = remoteFallbackGroundOffset_;
            if (!models.empty()) {
                remote.animationRemainder += dt * 1000.0 * (walking && !hasRunAnimation ? 2 : 1);
                const auto milliseconds = static_cast<std::uint64_t>(remote.animationRemainder);
                remote.animationRemainder -= milliseconds;
                remote.animation.update(milliseconds);
                const auto frame = std::min(remote.animation.frameIndex(), models.size() - 1);
                object.model = models[frame];
                offset = offsets[frame];
            }

            if (const auto frame = meleeFrame(id, walking)) {
                object.model = frame->model;
                offset = frame->groundOffset;
                if (!walking) {
                    pose.facing = frame->facing;
                }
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
        SDL_SetWindowTitle(host_.window(), title.c_str());
    }
}
