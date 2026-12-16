#include "WorldScene.h"

#include <algorithm>
#include <cmath>
#include <exception>
#include <iostream>
#include <numbers>
#include <set>
#include <utility>

#include "../OakwatchMelee.h"
#include "appearance/NpcAppearanceBuilder.h"
#include "definition/npc/NpcDefinition.h"
#include "graphics/animation/AnimationPlayer.h"
#include "graphics/animation/ModelAnimator.h"
#include "render/camera/LitWorldCamera.h"
#include "graphics/animation/AnimationLibrary.h"

namespace eld::client
{
    namespace
    {
        constexpr float NpcModelScale = 1.0f / 128.0f;

        eld::math::Vec2 tileCenter(eld::world::TilePosition tile)
        {
            return {static_cast<float>(tile.x) + 0.5f, static_cast<float>(tile.y) + 0.5f};
        }

        bool adjacent(eld::world::TilePosition from, eld::world::TilePosition to)
        {
            return from.plane == to.plane && std::abs(from.x - to.x) <= 1 && std::abs(from.y - to.y) <= 1;
        }
    }

    const WorldScene::NpcAppearance* WorldScene::prepareNpcAppearance(
        const ConfirmedNpc& npc,
        eld::graphics::AnimationLibrary& animations
    ) {
        const auto cacheDefinition = npc.cacheDefinition;
        const auto [entry, inserted] = npcAppearances_.try_emplace(cacheDefinition);
        if (!inserted) {
            return npc.definition && entry->second ? &*entry->second : nullptr;
        }

        try {
            if (npc.definitionError) {
                std::rethrow_exception(npc.definitionError);
            }
            if (!npc.definition) {
                std::cerr << "NPC presentation | missing cache definition " << cacheDefinition << '\n';
                return nullptr;
            }
            const auto& definition = *npc.definition;
            const auto body = eld::graphics::NpcAppearanceBuilder{}.build(definition, models_);
            if (!body || body->faces.empty()) {
                std::cerr << "NPC presentation | no native mesh for definition " << cacheDefinition << '\n';
                return nullptr;
            }

            NpcAppearance appearance{.base = {},
                                     .idle = {}, .walk = {}, .attack = {}, .death = {}};
            const auto makeFrame = [&](const eld::assets::model::Model& mesh, std::uint32_t end) {
                const auto model = modelLibrary_.create(mesh);
                const auto& bounds = model->bounds;
                return NpcFrame{model, bounds ? -bounds->minimum.y * NpcModelScale : 0.0f, end};
            };
            appearance.base = makeFrame(*body, 0);

            const auto bake = [&](std::optional<std::uint16_t> id) -> std::vector<NpcFrame> {
                if (!id) {
                    return {};
                }
                std::vector<NpcFrame> frames;
                try {
                    if (animations.contains(*id)) {
                        const auto sequence = animations.get(*id);
                        if (!sequence->frames.empty()) {
                            eld::graphics::AnimationPlayer timing;
                            timing.setAnimation(sequence);
                            const eld::graphics::ModelAnimator animator;
                            frames.reserve(sequence->frames.size());
                            std::uint32_t end = 0;
                            for (const auto& resolved : sequence->frames) {
                                const auto pose = resolved.primary;
                                const auto animated = animator.apply(*body, pose.frame(), pose.skeleton().slots);
                                end += timing.currentFrameDurationMilliseconds();
                                frames.push_back(makeFrame(animated.mesh, end));
                                timing.stepForward();
                            }
                            return frames;
                        }
                    }
                    std::cerr << "NPC presentation | no frames for sequence " << *id << '\n';
                } catch (const std::exception& error) {
                    std::cerr << "NPC presentation | sequence " << *id << " | " << error.what() << '\n';
                }
                return {};
            };

            appearance.idle = bake(definition.idleAnimationId);
            if (!definition.idleAnimationId) {
                std::cerr << "NPC presentation | no idle sequence for definition " << cacheDefinition << '\n';
            }
            appearance.walk = bake(definition.walkAnimationId);
            using namespace eld::app::oakwatch::melee;
            if (cacheDefinition == NativeGoblin) {
                appearance.attack = bake(GoblinAttack);
                appearance.death = bake(GoblinDeath);
            }

            return &entry->second.emplace(std::move(appearance));
        } catch (const std::exception& error) {
            std::cerr << "NPC presentation | definition " << cacheDefinition << " | " << error.what() << '\n';
            return nullptr;
        }
    }

    void WorldScene::presentNpcs(
        std::span<const ConfirmedNpc> npcs, std::span<const NpcSwing> swings,
        eld::graphics::AnimationLibrary& animations,
        const eld::world::World& world, const eld::world::TerrainOrigin& sceneOrigin,
        eld::render::RenderScene& scene, std::uint16_t tickMilliseconds
    ) {
        std::set<std::uint32_t> kept;
        scene.objects.reserve(scene.objects.size() + npcs.size());
        for (const auto& state : npcs) {
            auto live = npcs_.find(state.id);
            if (live != npcs_.end() && state.generation < live->second.confirmed.generation) {
                kept.insert(state.id);
                continue;
            }
            const auto* region = world.regionAt(state.tile);
            if (state.tile.plane != effectivePlane_ || !region || !renderedRegions_.contains(region->id)
                || !prepareNpcAppearance(state, animations)) {
                continue;
            }

            const auto center = tileCenter(state.tile);
            if (live == npcs_.end()) {
                live = npcs_.emplace(state.id, LiveNpc{
                    .confirmed = state, .slot = 0, .position = center, .stepStart = center,
                    .swingSeconds = std::nullopt}).first;
                live->second.slot = placeObject({}, scene);
            } else {
                auto& npc = live->second;
                if (npc.confirmed.generation != state.generation || npc.confirmed.cacheDefinition != state.cacheDefinition) {
                    npc = LiveNpc{
                        .confirmed = state, .slot = npc.slot, .position = center, .stepStart = center,
                        .swingSeconds = std::nullopt};
                } else {
                    if (state.dying && !npc.confirmed.dying) {
                        npc.position = center;
                        npc.remainingStepSeconds = 0.0f;
                        npc.deathSeconds = 0.0f;
                        npc.swingSeconds.reset();
                    } else if (npc.confirmed.tile != state.tile) {
                        if (!state.dying && tickMilliseconds > 0 && adjacent(npc.confirmed.tile, state.tile)) {
                            npc.stepStart = npc.position;
                            npc.stepSeconds = static_cast<float>(tickMilliseconds) / 1000.0f;
                            npc.remainingStepSeconds = npc.stepSeconds;
                        } else {
                            npc.position = center;
                            npc.remainingStepSeconds = 0.0f;
                        }
                    }
                    npc.confirmed = state;
                }
            }
            kept.insert(state.id);
        }

        freeObjectSlots_.reserve(freeObjectSlots_.size() + npcs_.size());
        std::erase_if(npcs_, [&](const auto& entry) {
            if (kept.contains(entry.first)) {
                return false;
            }
            releaseObject(entry.second.slot, scene);
            return true;
        });

        for (const auto& swing : swings) {
            const auto live = npcs_.find(swing.id);
            if (live == npcs_.end()) {
                continue;
            }
            auto& npc = live->second;
            if (swing.generation != npc.confirmed.generation || swing.serial <= npc.lastSwing || npc.confirmed.dying) {
                continue;
            }
            npc.lastSwing = swing.serial;
            npc.swingSeconds = 0.0f;
        }

        updateNpcs(0.0f, world, sceneOrigin, scene);
    }

    void WorldScene::updateNpcs(
        float elapsedSeconds, const eld::world::World& world,
        const eld::world::TerrainOrigin& sceneOrigin, eld::render::RenderScene& scene
    ) {
        for (auto& [id, npc] : npcs_) {
            if (npc.remainingStepSeconds > 0.0f) {
                npc.remainingStepSeconds = std::max(0.0f, npc.remainingStepSeconds - elapsedSeconds);
                const auto center = tileCenter(npc.confirmed.tile);
                const float fraction = 1.0f - npc.remainingStepSeconds / npc.stepSeconds;
                npc.position = {std::lerp(npc.stepStart.x, center.x, fraction),
                                std::lerp(npc.stepStart.y, center.y, fraction)};
                npc.walkSeconds += elapsedSeconds;
            } else {
                npc.walkSeconds = 0.0f;
                npc.idleSeconds += elapsedSeconds;
            }
            if (npc.confirmed.dying) {
                npc.deathSeconds += elapsedSeconds;
            }
            if (npc.swingSeconds) {
                *npc.swingSeconds += elapsedSeconds;
                const auto& attack = npcAppearances_.at(npc.confirmed.cacheDefinition)->attack;
                if (attack.empty() || *npc.swingSeconds * 1000.0f >= attack.back().endMilliseconds) {
                    npc.swingSeconds.reset();
                }
            }
            updateNpcObject(npc, world, sceneOrigin, scene.objects.at(npc.slot));
        }
    }

    void WorldScene::updateNpcObject(
        const LiveNpc& npc, const eld::world::World& world, const eld::world::TerrainOrigin& sceneOrigin,
        eld::render::RenderObject& object
    ) const {
        const eld::world::TilePosition tile{
            static_cast<int>(std::floor(npc.position.x)), static_cast<int>(std::floor(npc.position.y)),
            npc.confirmed.tile.plane,
        };
        const auto* region = world.regionAt(tile);
        const auto height = region && renderedRegions_.contains(region->id) && tile.plane == effectivePlane_
            ? supportHeight(*region, tile, {npc.position.x - tile.x, npc.position.y - tile.y})
            : std::nullopt;
        object.visible = height.has_value();
        if (!height) {
            return;
        }

        const auto& appearance = *npcAppearances_.at(npc.confirmed.cacheDefinition);
        const auto sample = [&](const std::vector<NpcFrame>& frames, float seconds, bool loop) -> const NpcFrame& {
            if (frames.empty()) {
                return appearance.base;
            }
            const float end = static_cast<float>(frames.back().endMilliseconds);
            const float milliseconds = seconds * 1000.0f;
            const float elapsed = loop ? std::fmod(milliseconds, end) : milliseconds;
            const auto next = std::ranges::upper_bound(frames, elapsed, {}, &NpcFrame::endMilliseconds);
            return next == frames.end() ? frames.back() : *next;
        };
        const NpcFrame* frame;
        if (npc.confirmed.dying) {
            frame = &sample(appearance.death, npc.deathSeconds, false);
        } else if (npc.swingSeconds) {
            frame = &sample(appearance.attack, *npc.swingSeconds, false);
        } else if (npc.remainingStepSeconds > 0.0f) {
            frame = &sample(appearance.walk, npc.walkSeconds, true);
        } else {
            frame = &sample(appearance.idle, npc.idleSeconds, true);
        }

        constexpr float RadiansPerFacing = std::numbers::pi_v<float> / 4.0f;
        object.model = frame->model;
        object.transform.position = {
            npc.position.x - sceneOrigin.x, *height + frame->groundOffset,
            -(npc.position.y - sceneOrigin.y),
        };
        object.transform.rotation.y = std::numbers::pi_v<float>
            - static_cast<float>(npc.confirmed.facing) * RadiansPerFacing;
        object.transform.scale = {NpcModelScale, NpcModelScale, -NpcModelScale};
    }

    std::optional<eld::math::Vec2> WorldScene::actorViewportAnchor(
        const eld::render::RenderScene& scene, std::size_t slot) const
    {
        const auto& camera = scene.camera;
        if (slot >= scene.objects.size() || camera.viewportWidth == 0 || camera.viewportHeight == 0) {
            return std::nullopt;
        }
        const auto& object = scene.objects[slot];
        const auto* model = object.visible && !object.overlay ? object.model.get() : nullptr;
        if (!model || !model->bounds) {
            return std::nullopt;
        }

        const auto center = (model->bounds->minimum + model->bounds->maximum) * 0.5f;
        const auto position = eld::render::buildModelMatrix(object.transform).transformPoint(center);
        const auto view = eld::render::opengl::buildLitWorldCamera(camera);
        const auto offset = position - camera.position;
        const auto depth = offset.dot(view.forward);
        if (!std::isfinite(depth) || depth <= 0 || depth < camera.nearPlane || depth > camera.farPlane) {
            return std::nullopt;
        }

        const eld::math::Vec2 pixel{
            (1.0f + offset.dot(view.right) * view.horizontalProjectionScale / depth)
                * 0.5f * camera.viewportWidth,
            (1.0f - offset.dot(view.up) * view.verticalProjectionScale / depth)
                * 0.5f * camera.viewportHeight,
        };
        if (!(pixel.x >= 0 && pixel.y >= 0 &&
              pixel.x < camera.viewportWidth && pixel.y < camera.viewportHeight)) {
            return std::nullopt;
        }
        return pixel;
    }

    std::optional<eld::math::Vec2> WorldScene::npcViewportAnchor(
        const eld::render::RenderScene& scene, std::uint32_t id, std::uint32_t generation) const
    {
        const auto npc = npcs_.find(id);
        if (npc == npcs_.end() || npc->second.confirmed.generation != generation) {
            return std::nullopt;
        }
        return actorViewportAnchor(scene, npc->second.slot);
    }

    std::shared_ptr<const eld::npc::NpcDefinition> WorldScene::npcDefinition(std::uint32_t id, std::uint32_t generation, std::uint16_t definitionId) const
    {
        const auto found = npcs_.find(id);
        return found != npcs_.end() && found->second.confirmed.generation == generation &&
            found->second.confirmed.cacheDefinition == definitionId
            ? found->second.confirmed.definition : nullptr;
    }

    void WorldScene::clearNpcs(eld::render::RenderScene& scene)
    {
        freeObjectSlots_.reserve(freeObjectSlots_.size() + npcs_.size());
        for (const auto& [id, npc] : npcs_) {
            releaseObject(npc.slot, scene);
        }
        npcs_.clear();
        npcAppearances_.clear();
    }
}
