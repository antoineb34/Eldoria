#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "Equipment.h"
#include "Inventory.h"
#include "Npc.h"
#include "SkillBook.h"
#include "WorldObject.h"

namespace eld::game
{
    struct AxeDefinition
    {
        ItemId item{};
        std::uint8_t requiredLevel = 1;
        std::uint16_t tier = 0;
    };

    // Rolls use a 256-point scale. High-level rates may exceed 255 and saturate.
    struct ChopRate
    {
        ItemId axe{};
        std::uint16_t low = 0;
        std::uint16_t high = 0;
    };

    struct TreeDefinition
    {
        TreeId id{};
        ItemStack product;
        Experience experience = 0;
        std::uint8_t requiredLevel = 1;
        std::uint32_t attemptTicks = 0;
        std::uint32_t minimumRespawnTicks = 0;
        std::uint32_t maximumRespawnTicks = 0;
        std::vector<ChopRate> rates;
    };

    struct GroundItemSettings
    {
        std::uint32_t privateTicks = 100;
        std::uint32_t lifetimeTicks = 300;
        std::size_t maxPiles = 128;
    };

    struct PlayerDeathSettings
    {
        std::optional<world::TilePosition> respawn;
        std::uint16_t deathTicks = 3;
    };

    struct GameplayContent
    {
        std::vector<ItemDefinition> items;
        std::vector<AxeDefinition> axes;
        std::vector<TreeDefinition> trees;
        std::vector<TreeSpawn> treeSpawns;
        std::vector<ItemStack> startingItems;
        Experience startingWoodcuttingExperience = 0;
        int maxApproachSteps = 32;
        GroundItemSettings groundItems;
        std::vector<EquipmentDefinition> equipment;
        std::vector<NpcDefinition> npcDefinitions;
        std::vector<NpcSpawn> npcSpawns;
        PlayerDeathSettings playerDeath;

        const ItemDefinition* findItem(ItemId id) const noexcept;
        const EquipmentDefinition* findEquipment(ItemId id) const noexcept;
        const NpcDefinition* findNpc(NpcDefinitionId id) const noexcept;
        const TreeDefinition* findTree(TreeId id) const noexcept;
        void validate() const;
    };
}
