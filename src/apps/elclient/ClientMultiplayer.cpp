#include "Client.h"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <utility>

#include "network/ClientSession.h"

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
        for (const auto& message : server_.takeMessages()) {
            if (const auto* join = std::get_if<eld::protocol::WorldJoined>(&message)) {
                joined_ = *join;
            } else if (const auto* tick = std::get_if<eld::protocol::GameplayTick>(&message)) {
                applySnapshot(tick->world);
            } else {
                endOnlineSession(std::get<Disconnected>(message).reason);
                return;
            }
        }

        if (pendingIntent_ && !onlineMovement_.awaitingReply() && !pendingCorrection_) {
            const auto intent = std::exchange(pendingIntent_, std::nullopt);
            submitOnlineWalk(*intent);
        }
    }

    void Client::applySnapshot(const eld::protocol::WorldSnapshot& snapshot)
    {
        const auto self = std::ranges::find(
            snapshot.players, joined_->selfId, &eld::protocol::PlayerState::playerId);
        const auto tile = tilePosition(self->tile);
        const auto previous = onlineMovement_.position();
        const auto correction = onlineMovement_.apply(snapshot, tile);

        if (!previous) {
            buildWorld(tile);
            const auto& object = scene_.objects.at(*playerObjectIndex_);
            remoteFallbackModel_ = object.model;
            remoteFallbackGroundOffset_ = playerGroundOffset_;
            std::cout << "online | joined as player " << joined_->selfId << std::endl;
        }

        if (!previous || pendingCorrection_ || correction != OnlineMovement::Correction::None) {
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

    void Client::submitOnlineWalk(WalkIntent intent)
    {
        if (disconnected_ || !onlineMovement_.position() || pendingCorrection_) {
            return;
        }
        if (onlineMovement_.awaitingReply()) {
            pendingIntent_ = intent;
            return;
        }

        const auto source = *onlineMovement_.position();
        std::vector<eld::world::TilePosition> route;
        if (intent.adjacentOnly) {
            if (!world_.canMove(source, intent.destination)) {
                return;
            }
            route.push_back(intent.destination);
        } else {
            auto path = pathfinder_.findPath(world_, source, intent.destination);
            if (path.status != eld::world::PathStatus::Success) {
                return;
            }
            route = std::move(path.tiles);
        }

        if (auto request = onlineMovement_.request(route)) {
            const auto sequence = server_.sendGameplay(std::move(*request));
            if (!sequence) {
                endOnlineSession("could not send movement");
                return;
            }
            onlineMovement_.predict(*sequence, std::move(route));
            startOnlineStep();
        }
    }

    bool Client::startOnlineStep()
    {
        if (pendingCorrection_ || playerController_.moving() ||
            onlineMovement_.position() != player_.tile) {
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

            auto& object = scene_.objects[remote.sceneSlot];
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
            const Player pose{{tileX, tileY, remote.to.plane}, {x - tileX, y - tileY}, remote.facing};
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
        pendingIntent_.reset();
        pendingCorrection_.reset();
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
