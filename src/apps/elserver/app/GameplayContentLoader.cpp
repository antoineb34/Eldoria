#include "app/GameplayContentLoader.h"

#include "apps/content/ContentJson.h"
#include "app/LiveGameplayTiming.h"
#include "world/World.h"

#include <algorithm>
#include <set>

namespace eld::elserver {
namespace {

using namespace app::content;
using namespace game;

ItemId item(const Json& row, std::string_view name = "item") {
    return ItemId{number<std::uint32_t>(row, name)};
}

ItemStack stack(const Json& row) {
    return {item(row), number<std::uint32_t>(row, "quantity")};
}

bool walkable(const world::World& world, world::TilePosition tile) {
    const auto* region = world.regionAt(tile);
    return region && !region->collision.blocked(tile);
}

NpcDefinition npc(const Json& n) {
    NpcDefinition result;
    result.id = NpcDefinitionId{number<std::uint32_t>(n, "id")};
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
    if (n.contains("loot")) result.loot = stack(n.at("loot"));
    return result;
}

FiremakingSettings firemaking(const Json& f, const world::World& world) {
    FiremakingSettings result{
        item(f, "tinderbox"), item(f, "logs"), item(f, "ashes"),
        number<std::uint8_t>(f, "level"), number<Experience>(f, "experience"),
        number<std::uint32_t>(f, "ignition_ticks"), number<std::uint32_t>(f, "lifetime_ticks"),
        number<std::size_t>(f, "maximum_fires"), array<world::TilePosition>(f, "tiles", tile)
    };
    for (const auto t : result.allowedTiles) {
        if (!walkable(world, t)) throw std::invalid_argument("A firemaking tile is blocked or unloaded");
    }
    if (f.contains("areas")) {
        if (!f.at("areas").is_array()) throw std::invalid_argument("Firemaking areas must be an array");
        for (const auto& area : f.at("areas")) {
            const auto center = tile(area.at("center"));
            const auto radius = number<int>(area, "radius");
            if (radius < 0 || radius > 32 || !world.regionAt(center)) {
                throw std::invalid_argument("Invalid or unloaded firemaking area");
            }
            for (int y = -radius; y <= radius; ++y) {
                for (int x = -radius; x <= radius; ++x) {
                    const world::TilePosition t{center.x + x, center.y + y, center.plane};
                    if (walkable(world, t)) result.allowedTiles.push_back(t);
                }
            }
        }
    }
    return result;
}

}

game::GameplayContent loadGameplayContent(const app::content::ProjectContent& project, const world::World& world) {
    try {
        const auto data = readJson(project.gameplay);
        version(data);
        GameplayContent content;
        content.items = array<ItemDefinition>(data, "items", [](const Json& row) {
            return ItemDefinition{item(row, "id"), number<std::uint32_t>(row, "stack_limit", 1)};
        });
        content.startingItems = array<ItemStack>(data, "starting_items", stack);
        content.startingWoodcuttingExperience = number(data, "starting_woodcutting_experience", content.startingWoodcuttingExperience);
        content.maxApproachSteps = number(data, "max_approach_steps", content.maxApproachSteps);
        if (data.contains("ground_items")) {
            const auto& ground = data.at("ground_items");
            content.groundItems.privateTicks = number(ground, "private_ticks", content.groundItems.privateTicks);
            content.groundItems.lifetimeTicks = number(ground, "lifetime_ticks", content.groundItems.lifetimeTicks);
            content.groundItems.maxPiles = number(ground, "maximum_piles", content.groundItems.maxPiles);
        }
        content.axes = array<AxeDefinition>(data, "axes", [](const Json& row) {
            return AxeDefinition{item(row), number<std::uint8_t>(row, "level"), number<std::uint16_t>(row, "tier")};
        });
        content.trees = array<TreeDefinition>(data, "trees", [](const Json& row) {
            return TreeDefinition{TreeId{number<std::uint32_t>(row, "id")}, stack(row.at("product")),
                number<Experience>(row, "experience"), number<std::uint8_t>(row, "level"),
                number<std::uint32_t>(row, "attempt_ticks"), number<std::uint32_t>(row, "respawn_min_ticks"),
                number<std::uint32_t>(row, "respawn_max_ticks"), array<ChopRate>(row, "rates", [](const Json& rate) {
                    return ChopRate{item(rate), number<std::uint16_t>(rate, "low"), number<std::uint16_t>(rate, "high")};
                })};
        });
        if (data.contains("pickaxe")) {
            const auto& row = data.at("pickaxe");
            content.pickaxe = PickaxeDefinition{item(row), number<std::uint8_t>(row, "level"),
                                              number<std::uint32_t>(row, "attempt_ticks")};
        }
        content.rocks = array<RockDefinition>(data, "rocks", [](const Json& row) {
            return RockDefinition{RockId{number<std::uint32_t>(row, "id")}, stack(row.at("product")),
                number<Experience>(row, "experience"), number<std::uint8_t>(row, "level"),
                number<std::uint32_t>(row, "respawn_ticks"), number<std::uint16_t>(row, "low"),
                number<std::uint16_t>(row, "high")};
        });
        if (data.contains("firemaking")) content.firemaking = firemaking(data.at("firemaking"), world);
        content.equipment = array<EquipmentDefinition>(data, "equipment", [](const Json& row) {
            return EquipmentDefinition{item(row), number<std::uint8_t>(row, "required_attack"),
                number<std::int16_t>(row, "stab_attack", 0), number<std::int16_t>(row, "melee_strength", 0),
                number<std::int16_t>(row, "crush_defence", 0), number<std::uint16_t>(row, "attack_ticks")};
        });
        content.npcDefinitions = array<NpcDefinition>(data, "npcs", npc);
        content.npcSpawns = array<NpcSpawn>(data, "npc_spawns", [](const Json& row) {
            return NpcSpawn{NpcDefinitionId{number<std::uint32_t>(row, "npc")}, tile(row.at("tile"))};
        });
        if (data.contains("player_death")) {
            const auto& row = data.at("player_death");
            if (row.contains("respawn")) content.playerDeath.respawn = tile(row.at("respawn"));
            content.playerDeath.deathTicks = number(row, "death_ticks", content.playerDeath.deathTicks);
        }
        for (const auto& binding : project.placements) {
            const auto* region = world.regionAt(binding.tile);
            if (!region) throw std::invalid_argument("Unloaded placement region for " + binding.key);
            placementOrdinal(binding, *region);
            if (binding.rock) {
                content.rockSpawns.push_back({binding.key, RockId{binding.definition}, binding.tile, binding.width, binding.length});
            } else {
                content.treeSpawns.push_back({binding.key, TreeId{binding.definition}, binding.tile, binding.width, binding.length});
            }
        }
        for (const auto& entry : content.items) {
            if (!project.item(static_cast<std::uint32_t>(entry.id))) {
                throw std::invalid_argument("Missing appearance for gameplay item " +
                                            std::to_string(static_cast<std::uint32_t>(entry.id)));
            }
        }
        for (const auto& entry : content.npcDefinitions) {
            if (!project.npc(static_cast<std::uint32_t>(entry.id))) {
                throw std::invalid_argument("Missing appearance for gameplay NPC " +
                                            std::to_string(static_cast<std::uint32_t>(entry.id)));
            }
        }
        for (const auto& axe : content.axes) {
            const auto* visual = project.item(static_cast<std::uint32_t>(axe.item));
            if (!visual || !visual->woodcuttingTool) throw std::invalid_argument("Axe is missing its woodcutting animation binding");
        }
        if (project.skilling.has_value() != content.pickaxe.has_value() ||
            project.skilling.has_value() != content.firemaking.has_value() ||
            (project.skilling && (project.skilling->miningTool != static_cast<std::uint32_t>(content.pickaxe->item) ||
             project.skilling->ignitionTool != static_cast<std::uint32_t>(content.firemaking->tinderbox) ||
             project.skilling->fuelItem != static_cast<std::uint32_t>(content.firemaking->logs)))) {
            throw std::invalid_argument("Skilling rules and presentation bind different tools");
        }
        if (project.melee && !content.findEquipment(ItemId{project.melee->weapon})) {
            throw std::invalid_argument("Melee presentation references a weapon without equipment rules");
        }
        if (content.playerDeath.respawn && !walkable(world, *content.playerDeath.respawn)) {
            throw std::invalid_argument("Player respawn tile is blocked or unloaded");
        }
        content.validate();
        useRunningTick(content);
        return content;
    } catch (const std::exception& error) {
        throw std::invalid_argument(project.gameplay.string() + ": " + error.what());
    }
}

}
