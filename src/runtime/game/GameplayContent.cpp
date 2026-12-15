#include "GameplayContent.h"

#include <algorithm>
#include <limits>
#include <set>
#include <stdexcept>

namespace eld::game
{
    const ItemDefinition* GameplayContent::findItem(ItemId id) const noexcept
    {
        const auto match = std::ranges::find(items, id, &ItemDefinition::id);
        return match == items.end() ? nullptr : &*match;
    }

    const TreeDefinition* GameplayContent::findTree(TreeId id) const noexcept
    {
        const auto match = std::ranges::find(trees, id, &TreeDefinition::id);
        return match == trees.end() ? nullptr : &*match;
    }

    const RockDefinition* GameplayContent::findRock(RockId id) const noexcept
    {
        const auto match = std::ranges::find(rocks, id, &RockDefinition::id);
        return match == rocks.end() ? nullptr : &*match;
    }

    const EquipmentDefinition* GameplayContent::findEquipment(ItemId id) const noexcept
    {
        const auto match = std::ranges::find(equipment, id, &EquipmentDefinition::item);
        return match == equipment.end() ? nullptr : &*match;
    }

    const NpcDefinition* GameplayContent::findNpc(NpcDefinitionId id) const noexcept
    {
        const auto match = std::ranges::find(npcDefinitions, id, &NpcDefinition::id);
        return match == npcDefinitions.end() ? nullptr : &*match;
    }

    void GameplayContent::validate() const
    {
        if (maxApproachSteps <= 0 || startingWoodcuttingExperience > SkillBook::MaximumExperience) {
            throw std::invalid_argument("Invalid gameplay movement or starting skill settings");
        }
        if (groundItems.lifetimeTicks == 0 || groundItems.privateTicks > groundItems.lifetimeTicks) {
            throw std::invalid_argument("Invalid ground item lifetime settings");
        }
        if (npcMovementInterval == 0) {
            throw std::invalid_argument("NPC movement interval must be at least one tick");
        }
        if (playerDeath.deathTicks == 0) {
            throw std::invalid_argument("Player death duration must be positive");
        }
        std::set<ItemId> itemIds;
        for (const auto& item : items) {
            if (item.id == ItemId{} || item.stackLimit == 0 || !itemIds.insert(item.id).second) {
                throw std::invalid_argument("Invalid or duplicate gameplay item " +
                    std::to_string(static_cast<std::uint32_t>(item.id)));
            }
        }
        if (firemaking) {
            const auto& settings = *firemaking;
            if (!findItem(settings.tinderbox) || !findItem(settings.logs) || !findItem(settings.ashes) ||
                settings.tinderbox == settings.logs || settings.tinderbox == settings.ashes ||
                settings.logs == settings.ashes || settings.requiredLevel == 0 ||
                settings.requiredLevel > SkillBook::MaximumLevel || settings.ignitionTicks == 0 ||
                settings.lifetimeTicks == 0 || settings.maxFires == 0 || groundItems.maxPiles == 0 ||
                settings.allowedTiles.empty()) {
                throw std::invalid_argument("Invalid Firemaking settings");
            }
        }
        std::set<ItemId> equipmentIds;
        for (const auto& definition : equipment) {
            const auto* item = findItem(definition.item);
            if (!item || item->stackLimit != 1 || definition.requiredAttack == 0 ||
                definition.requiredAttack > SkillBook::MaximumLevel || definition.attackTicks == 0 ||
                !equipmentIds.insert(definition.item).second) {
                throw std::invalid_argument("Invalid or duplicate melee equipment " +
                    std::to_string(static_cast<std::uint32_t>(definition.item)));
            }
        }
        std::set<NpcDefinitionId> npcIds;
        for (const auto& npc : npcDefinitions) {
            if (npc.id == NpcDefinitionId{} || !npcIds.insert(npc.id).second ||
                npc.maxHealth == 0 || npc.defenceLevel == 0 ||
                npc.attackRoll == std::numeric_limits<std::uint32_t>::max() ||
                npc.attackTicks == 0 || npc.retaliationDelayTicks == 0 ||
                npc.leashRadius == 0 || npc.wanderRadius > npc.leashRadius ||
                (npc.wanderRadius != 0 && npc.wanderTicks == 0) ||
                npc.deathTicks == 0 || npc.respawnTicks == 0) {
                throw std::invalid_argument("Invalid or duplicate NPC definition " +
                    std::to_string(static_cast<std::uint32_t>(npc.id)));
            }
            if (npc.loot) {
                const auto* item = findItem(npc.loot->item);
                if (!item || !Inventory{}.canAdd(*item, npc.loot->quantity) || groundItems.maxPiles == 0) {
                    throw std::invalid_argument("Invalid loot for NPC definition " +
                        std::to_string(static_cast<std::uint32_t>(npc.id)));
                }
            }
        }
        if (npcSpawns.size() > std::numeric_limits<std::uint32_t>::max() ||
            std::ranges::any_of(npcSpawns, [&npcIds](const auto& spawn) {
                return !npcIds.contains(spawn.definition);
            })) {
            throw std::invalid_argument("Invalid NPC spawn definition");
        }
        std::set<ItemId> axeIds;
        for (const auto& axe : axes) {
            if (!itemIds.contains(axe.item) || axe.requiredLevel == 0 ||
                axe.requiredLevel > SkillBook::MaximumLevel || !axeIds.insert(axe.item).second) {
                throw std::invalid_argument("Invalid or duplicate woodcutting axe " +
                    std::to_string(static_cast<std::uint32_t>(axe.item)));
            }
        }
        std::set<TreeId> treeIds;
        for (const auto& tree : trees) {
            const auto* product = findItem(tree.product.item);
            if (tree.id == TreeId{} || !treeIds.insert(tree.id).second || !product ||
                !Inventory{}.canAdd(*product, tree.product.quantity) ||
                tree.requiredLevel == 0 || tree.requiredLevel > SkillBook::MaximumLevel ||
                tree.attemptTicks == 0 || tree.minimumRespawnTicks == 0 ||
                tree.maximumRespawnTicks < tree.minimumRespawnTicks || tree.rates.empty()) {
                throw std::invalid_argument("Invalid woodcutting tree definition " +
                    std::to_string(static_cast<std::uint32_t>(tree.id)));
            }
            std::set<ItemId> rateAxes;
            for (const auto& rate : tree.rates) {
                if (!axeIds.contains(rate.axe) || !rateAxes.insert(rate.axe).second ||
                    rate.high < rate.low) {
                    throw std::invalid_argument("Invalid success rates for woodcutting tree " +
                        std::to_string(static_cast<std::uint32_t>(tree.id)));
                }
            }
        }
        std::set<std::string> placements;
        for (const auto& spawn : treeSpawns) {
            if (spawn.placementKey.empty() || !placements.insert(spawn.placementKey).second ||
                !treeIds.contains(spawn.tree) || spawn.width <= 0 || spawn.length <= 0) {
                throw std::invalid_argument("Invalid or duplicate tree placement " + spawn.placementKey);
            }
        }
        if (pickaxe) {
            const auto* item = findItem(pickaxe->item);
            if (!item || item->stackLimit != 1 || pickaxe->requiredLevel == 0 ||
                pickaxe->requiredLevel > SkillBook::MaximumLevel || pickaxe->attemptTicks == 0) {
                throw std::invalid_argument("Invalid mining pickaxe definition");
            }
        }
        std::set<RockId> rockIds;
        for (const auto& rock : rocks) {
            const auto* product = findItem(rock.product.item);
            if (!pickaxe || rock.id == RockId{} || !rockIds.insert(rock.id).second ||
                !product || !Inventory{}.canAdd(*product, rock.product.quantity) ||
                rock.requiredLevel == 0 || rock.requiredLevel > SkillBook::MaximumLevel ||
                rock.respawnTicks == 0 || rock.high < rock.low) {
                throw std::invalid_argument("Invalid mining rock definition " +
                    std::to_string(static_cast<std::uint32_t>(rock.id)));
            }
        }
        for (const auto& spawn : rockSpawns) {
            if (spawn.placementKey.empty() || !placements.insert(spawn.placementKey).second ||
                !rockIds.contains(spawn.rock) || spawn.width <= 0 || spawn.length <= 0) {
                throw std::invalid_argument("Invalid or duplicate rock placement " + spawn.placementKey);
            }
        }
    }
}
