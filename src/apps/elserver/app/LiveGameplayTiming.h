#pragma once

#include "protocol/GameplayTiming.h"
#include <limits>
#include <stdexcept>
#include <type_traits>
#include "game/GameplayContent.h"

namespace eld::elserver
{
    inline void useRunningTick(game::GameplayContent& content)
    {
        constexpr auto TicksPerClassicTick = app::ClassicGameplayTick / app::PlayerRunStep;
        const auto scale = [](auto& ticks) {
            using T = std::remove_reference_t<decltype(ticks)>;
            if (ticks > std::numeric_limits<T>::max() / TicksPerClassicTick) {
                throw std::invalid_argument("Gameplay duration exceeds the running tick range");
            }
            ticks = static_cast<T>(ticks * TicksPerClassicTick);
        };
        for (auto& tree : content.trees) {
            scale(tree.attemptTicks);
            scale(tree.minimumRespawnTicks);
            scale(tree.maximumRespawnTicks);
        }
        if (content.pickaxe) {
            scale(content.pickaxe->attemptTicks);
        }
        for (auto& rock : content.rocks) {
            scale(rock.respawnTicks);
        }
        if (auto& firemaking = content.firemaking) {
            scale(firemaking->ignitionTicks);
            scale(firemaking->lifetimeTicks);
        }
        for (auto& equipment : content.equipment) {
            scale(equipment.attackTicks);
        }
        for (auto& npc : content.npcDefinitions) {
            scale(npc.attackTicks);
            scale(npc.retaliationDelayTicks);
            scale(npc.wanderTicks);
            scale(npc.deathTicks);
            scale(npc.respawnTicks);
        }
        content.npcMovementInterval = TicksPerClassicTick;
        scale(content.playerDeath.deathTicks);
        scale(content.groundItems.privateTicks);
        scale(content.groundItems.lifetimeTicks);
    }
}
