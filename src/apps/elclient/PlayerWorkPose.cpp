#include "PlayerWorkPose.h"

#include "../StarterFiremaking.h"
#include "../StarterMining.h"

#include <algorithm>

namespace eld::client
{
    std::optional<eld::graphics::ConfirmedChopPose> confirmedPlayerWorkPose(
        const protocol::GameplayTick& tick, std::uint32_t playerId)
    {
        const auto player = std::ranges::find(tick.world.players, playerId, &protocol::PlayerState::playerId);
        if (player == tick.world.players.end()) {
            return std::nullopt;
        }
        const auto facing = static_cast<eld::world::FacingDirection>(player->facing);
        if (tick.skilling) {
            const auto owner = std::ranges::find(tick.world.players, tick.owner.playerId,
                                                 &protocol::PlayerState::playerId);
            if (owner == tick.world.players.end() || player->tile.plane != owner->tile.plane) {
                return std::nullopt;
            }
            const auto work = std::ranges::find(tick.skilling->poses, playerId, &protocol::WorkPose::playerId);
            if (work != tick.skilling->poses.end()) {
                const auto item = work->kind == protocol::WorkKind::Mine ? app::starter::BronzePickaxe
                                                                        : app::starter::Tinderbox;
                if (work->toolItemId != static_cast<std::uint32_t>(item)) {
                    return std::nullopt;
                }
                return eld::graphics::ConfirmedChopPose{
                    work->actionSequence, work->toolItemId, work->poseStartTick, facing};
            }
        }

        // ActorPoses carries Chop even when the skilling view is present.
        const auto pose = std::ranges::find(tick.actors.entries, playerId, &protocol::ActorPose::playerId);
        if (pose == tick.actors.entries.end() || !pose->chop) {
            return std::nullopt;
        }
        const auto& chop = *pose->chop;
        return eld::graphics::ConfirmedChopPose{chop.actionSequence, chop.axeItemId, chop.startTick, facing};
    }
}
