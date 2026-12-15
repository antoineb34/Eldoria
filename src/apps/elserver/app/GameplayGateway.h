#pragma once

#include <span>
#include <vector>

#include "GameplayTick.h"
#include "game/GameWorld.h"
#include "session/GameplayIngress.h"

namespace eld::elserver
{
    struct PlayerGameplayEvent
    {
        game::PlayerId player;
        protocol::GameplayEvent event;
    };

    std::vector<PlayerGameplayEvent> advanceGameplayTick(
        game::GameWorld& world, std::span<const ReceivedCommand> received);

    protocol::GameplayTick makeGameplayView(
        const game::GameWorld& world, game::PlayerId recipient,
        std::span<const PlayerGameplayEvent> events, std::uint32_t compatibilityId = 0);
}
