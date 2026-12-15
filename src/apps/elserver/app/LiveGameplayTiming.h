#pragma once

#include "../../GameplayTiming.h"
#include "game/GameplayContent.h"

namespace eld::elserver
{
    inline void useRunningTick(game::GameplayContent& content)
    {
        constexpr auto TicksPerClassicTick = app::ClassicGameplayTick / app::PlayerRunStep;
        for (auto& tree : content.trees) {
            tree.attemptTicks *= TicksPerClassicTick;
            tree.minimumRespawnTicks *= TicksPerClassicTick;
            tree.maximumRespawnTicks *= TicksPerClassicTick;
        }
        if (content.pickaxe) {
            content.pickaxe->attemptTicks *= TicksPerClassicTick;
        }
        for (auto& rock : content.rocks) {
            rock.respawnTicks *= TicksPerClassicTick;
        }
        if (auto& firemaking = content.firemaking) {
            firemaking->ignitionTicks *= TicksPerClassicTick;
            firemaking->lifetimeTicks *= TicksPerClassicTick;
        }
        for (auto& equipment : content.equipment) {
            equipment.attackTicks *= TicksPerClassicTick;
        }
        for (auto& npc : content.npcDefinitions) {
            npc.attackTicks *= TicksPerClassicTick;
            npc.retaliationDelayTicks *= TicksPerClassicTick;
            npc.wanderTicks *= TicksPerClassicTick;
            npc.deathTicks *= TicksPerClassicTick;
            npc.respawnTicks *= TicksPerClassicTick;
        }
        content.npcMovementInterval = TicksPerClassicTick;
        content.playerDeath.deathTicks *= TicksPerClassicTick;
        content.groundItems.privateTicks *= TicksPerClassicTick;
        content.groundItems.lifetimeTicks *= TicksPerClassicTick;
    }
}
