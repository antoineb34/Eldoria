#pragma once

#include "apps/content/ContentJson.h"
#include "apps/content/ProjectContent.h"
#include "game/Npc.h"

namespace eld::app::content {

inline game::NpcDefinition readNpcRule(const Json& n) {
    game::NpcDefinition result;
    result.id = game::NpcDefinitionId{number<std::uint32_t>(n, "id")};
    result.maxHealth = number(n, "health", result.maxHealth);
    result.defenceLevel = number(n, "defence_level", result.defenceLevel);
    result.stabDefence = number(n, "stab_defence", result.stabDefence);
    result.attackRoll = number(n, "attack_roll", result.attackRoll);
    result.maxHit = number(n, "max_hit", result.maxHit);
    result.attackTicks = number(n, "attack_ticks", result.attackTicks);
    result.retaliationDelayTicks = number(n, "retaliation_ticks", result.retaliationDelayTicks);
    result.leashRadius = number(n, "leash", result.leashRadius);
    result.wanderRadius = number(n, "wander_radius", result.wanderRadius);
    result.wanderTicks = number(n, "wander_ticks", result.wanderTicks);
    result.deathTicks = number(n, "death_ticks", result.deathTicks);
    result.respawnTicks = number(n, "respawn_ticks", result.respawnTicks);
    if (n.contains("loot")) {
        const auto& loot = n.at("loot");
        result.loot = game::ItemStack{game::ItemId{number<std::uint32_t>(loot, "item")}, number<std::uint32_t>(loot, "quantity")};
    }
    return result;
}

inline NpcAppearance readNpcAppearance(const Json& n) {
    const auto optional = [&](const char* key) -> std::optional<std::uint16_t> {
        return n.contains(key) ? std::optional{number<std::uint16_t>(n, key)} : std::nullopt;
    };
    return {number<std::uint32_t>(n, "id"), number<std::uint16_t>(n, "native"),
            optional("attack"), optional("block"), optional("death")};
}

inline game::NpcSpawn readNpcSpawn(const Json& n) {
    const auto facing = number<std::uint8_t>(n, "facing", 4);
    if (facing > 7) throw std::invalid_argument("NPC facing must be 0–7 (clockwise from north)");
    return {game::NpcDefinitionId{number<std::uint32_t>(n, "npc")}, tile(n.at("tile")),
            static_cast<world::FacingDirection>(facing)};
}

}
