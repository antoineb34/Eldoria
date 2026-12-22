#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "world/Position.h"

namespace eld::asset { class Assets; }
namespace eld::world { class Region; }

namespace eld::app::content {

struct ItemAppearance {
    std::uint32_t item;
    std::uint16_t nativeItem;
    bool woodcuttingTool = false;
    bool groundModel = false;
    std::optional<std::uint16_t> attack;
};

struct NpcAppearance {
    std::uint32_t npc;
    std::uint16_t nativeNpc;
    std::optional<std::uint16_t> attack;
    std::optional<std::uint16_t> block;
    std::optional<std::uint16_t> death;
};

struct Placement {
    std::string key;
    std::uint32_t definition;
    world::TilePosition tile;
    int width;
    int length;
    std::uint16_t ready;
    std::uint16_t depleted;
    std::vector<std::uint8_t> shapes;
    std::optional<std::uint8_t> turn;
    bool solid = false;
    bool rock = false;
};

struct SkillingAppearance {
    std::uint32_t miningTool;
    std::uint32_t ignitionTool;
    std::uint32_t fuelItem;
    std::uint16_t miningSequence;
    std::uint16_t ignitionSequence;
    std::uint16_t fireLocation;
    std::uint16_t fireSequence;
};

struct MeleeAppearance {
    std::uint32_t weapon;
    std::uint16_t attack;
    std::uint16_t death;
};

struct MovementSequences {
    std::uint16_t idle;
    std::uint16_t walk;
    std::uint16_t run;
};

struct ProjectContent {
    std::string world;
    std::string profile;
    std::uint32_t compatibilityId{};
    MovementSequences movement{};
    world::TilePosition initialTile{};
    std::vector<world::TilePosition> playerSpawns;
    std::vector<world::TilePosition> regionCenters;
    std::vector<std::uint16_t> regions;
    bool filterBlockedSpawns = false;
    std::size_t playerLimit = 8;
    std::vector<Placement> placements;
    std::vector<ItemAppearance> items;
    std::vector<NpcAppearance> npcs;
    std::optional<SkillingAppearance> skilling;
    std::optional<MeleeAppearance> melee;
    std::filesystem::path animationBindings;
    std::filesystem::path animationProvenance;
    std::filesystem::path gameplay;

    const ItemAppearance* item(std::uint32_t id) const;
    std::optional<std::uint16_t> weaponAttack(std::uint32_t itemId) const;
    const NpcAppearance* npc(std::uint32_t id) const;
    const Placement* placement(std::string_view key) const;
    void validateAssets(const asset::Assets& assets) const;
};

std::filesystem::path defaultDirectory();
ProjectContent load(const std::filesystem::path& directory,
                    std::string_view world, std::string_view profile);
std::size_t placementOrdinal(const Placement& binding, const world::Region& region);

}
