#include "apps/content/ProjectContent.h"

#include "manifest/ContentJson.h"
#include "manifest/NpcContent.h"
#include "apps/content/animation/AnimationPresentationCatalog.h"
#include "assets/Assets.h"
#include "world/World.h"

#include <algorithm>
#include <functional>
#include <set>
#include <tuple>

namespace eld::app::content {
namespace {

using namespace manifest;

std::filesystem::path contentFile(const std::filesystem::path& root, const Json& value) {
    const std::filesystem::path relative = value.get<std::string>();
    const auto resolved = (root / relative).lexically_normal();
    const auto child = resolved.lexically_relative(root);
    if (relative.empty() || relative.is_absolute() || child.empty() || *child.begin() == ".." ||
        !std::filesystem::is_regular_file(resolved)) {
        throw std::invalid_argument("Invalid project content file " + relative.string());
    }
    return resolved;
}

template<class Range, class Key>
void unique(const Range& values, Key key, std::string_view name) {
    std::set<std::decay_t<decltype(std::invoke(key, values.front()))>> keys;
    for (const auto& value : values) {
        if (!keys.insert(std::invoke(key, value)).second) {
            throw std::invalid_argument("Duplicate " + std::string(name));
        }
    }
}

Placement readPlacement(const Json& value) {
    Placement p{
        .key = value.at("key").get<std::string>(),
        .definition = number<std::uint32_t>(value, "definition"),
        .tile = tile(value.at("tile")),
        .width = number<int>(value, "width", 1),
        .length = number<int>(value, "length", 1),
        .ready = number<std::uint16_t>(value, "ready"),
        .depleted = number<std::uint16_t>(value, "depleted"),
        .shapes = array<std::uint8_t>(value, "shapes", integer<std::uint8_t>),
        .solid = value.value("solid", false)
    };
    if (value.contains("turn")) p.turn = number<std::uint8_t>(value, "turn");
    const auto kind = value.at("kind").get<std::string>();
    if (kind == "rock") p.rock = true;
    if ((kind != "tree" && kind != "rock") || p.key.empty() || p.key.size() > 128 ||
        p.definition == 0 || p.width <= 0 || p.length <= 0 ||
        p.width > 64 || p.length > 64 || p.tile.x + p.width > 16384 ||
        p.tile.y + p.length > 16384 || p.shapes.empty() ||
        std::ranges::any_of(p.shapes, [](auto shape) { return shape > 22; }) ||
        (p.turn && *p.turn > 3)) {
        throw std::invalid_argument("Invalid placement " + p.key);
    }
    return p;
}

}

std::filesystem::path defaultDirectory() { return ELDORIA_PROJECT_CONTENT_DIRECTORY; }

ProjectContent load(const std::filesystem::path& directory, std::string_view world, std::string_view name) {
    if (world.empty() || world.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") !=
        std::string_view::npos) {
        throw std::invalid_argument("Invalid world name " + std::string(world));
    }
    const auto root = std::filesystem::absolute(directory).lexically_normal();
    const auto path = root / "worlds" / (std::string(world) + ".json");
    try {
        const auto document = readJson(path);
        version(document);
        const auto& profiles = document.at("profiles");
        if (!profiles.is_object()) throw std::invalid_argument("profiles must be an object");
        std::set<std::uint32_t> ids;
        for (const auto& entry : profiles) {
            const auto id = number<std::uint32_t>(entry, "compatibility_id");
            if (id == 0 || !ids.insert(id).second) throw std::invalid_argument("Invalid or duplicate compatibility ID");
        }
        const auto& selected = profiles.at(name);
        ProjectContent content;
        content.world = world;
        content.profile = name;
        content.compatibilityId = number<std::uint32_t>(selected, "compatibility_id");
        content.initialTile = tile(selected.at("start"));
        const auto& motion = selected.contains("movement_sequences")
            ? selected.at("movement_sequences") : document.at("movement_sequences");
        content.movement = {number<std::uint16_t>(motion, "idle"), number<std::uint16_t>(motion, "walk"),
                            number<std::uint16_t>(motion, "run")};
        content.playerLimit = number<std::size_t>(selected, "player_limit", std::size_t{8});
        if (content.playerLimit == 0 || content.playerLimit > 8) throw std::invalid_argument("player_limit must be 1 through 8");

        content.playerSpawns = array<world::TilePosition>(selected, "spawns", tile);
        if (selected.contains("spawn_radius")) {
            const auto radius = number<int>(selected, "spawn_radius");
            if (!content.playerSpawns.empty() || radius < 0 || radius > 8) {
                throw std::invalid_argument("spawn_radius requires an empty spawn list and a radius from 0 through 8");
            }
            content.playerSpawns.push_back(content.initialTile);
            for (int y = -radius; y <= radius; ++y) {
                for (int x = -radius; x <= radius; ++x) {
                    if (x || y) content.playerSpawns.push_back(tile(Json::array({
                        content.initialTile.x + x, content.initialTile.y + y, content.initialTile.plane})));
                }
            }
        }
        if (content.playerSpawns.empty()) throw std::invalid_argument("No player spawn tiles");
        unique(content.playerSpawns, [](const auto& p) { return std::tuple(p.x, p.y, p.plane); }, "player spawn tile");
        content.regionCenters = array<world::TilePosition>(selected, "optional_region_windows", tile);
        content.regions = array<std::uint16_t>(selected, "regions", integer<std::uint16_t>);
        unique(content.regions, std::identity{}, "required region");
        if (content.regions.empty()) throw std::invalid_argument("No required regions");
        content.filterBlockedSpawns = selected.value("filter_blocked_spawns", false);
        content.animationBindings = contentFile(root, document.at("animation_bindings"));
        content.animationProvenance = contentFile(root, document.at("animation_provenance"));
        content.gameplay = contentFile(root, selected.at("gameplay"));

        const auto appearance = readJson(contentFile(root, selected.at("appearance")));
        version(appearance);
        content.items = array<ItemAppearance>(appearance, "items", [](const Json& item) {
            return ItemAppearance{number<std::uint32_t>(item, "id"), number<std::uint16_t>(item, "native"),
                                  item.value("woodcutting_tool", false), item.value("ground_model", false),
                                  item.contains("attack") ? std::optional{number<std::uint16_t>(item, "attack")}
                                                          : std::nullopt};
        });
        content.npcs = array<NpcAppearance>(appearance, "npcs", readNpcAppearance);
        content.placements = array<Placement>(appearance, "placements", readPlacement);
        unique(content.items, &ItemAppearance::item, "item appearance ID");
        unique(content.npcs, &NpcAppearance::npc, "NPC appearance ID");
        unique(content.placements, &Placement::key, "placement key");
        unique(content.placements, [](const auto& p) { return std::tuple(p.tile.x,p.tile.y,p.tile.plane,p.ready); },
               "native placement selector");

        if (appearance.contains("skilling")) {
            const auto& s = appearance.at("skilling");
            content.skilling = SkillingAppearance{
                number<std::uint32_t>(s, "mining_tool"), number<std::uint32_t>(s, "ignition_tool"),
                number<std::uint32_t>(s, "fuel_item"),
                number<std::uint16_t>(s, "mining_sequence"), number<std::uint16_t>(s, "ignition_sequence"),
                number<std::uint16_t>(s, "fire_location"), number<std::uint16_t>(s, "fire_sequence")};
            const auto* ignition = content.item(content.skilling->ignitionTool);
            const auto* fuel = content.item(content.skilling->fuelItem);
            if (!content.item(content.skilling->miningTool) || !ignition || !fuel ||
                ignition->nativeItem == fuel->nativeItem) {
                throw std::invalid_argument("Skilling presentation references unknown or ambiguous tools or fuel");
            }
        }
        if (appearance.contains("melee")) {
            const auto& m = appearance.at("melee");
            content.melee = MeleeAppearance{number<std::uint32_t>(m, "weapon"),
                number<std::uint16_t>(m, "attack"), number<std::uint16_t>(m, "death")};
            if (!content.item(content.melee->weapon)) throw std::invalid_argument("Melee references an unknown weapon");
        }
        for (const auto& binding : content.items) {
            if (!binding.attack) continue;
            if (!content.melee) throw std::invalid_argument("Weapon animations require a melee profile");
            if (binding.item == content.melee->weapon && binding.attack != content.melee->attack)
                throw std::invalid_argument("Conflicting attack sequences for the default melee weapon");
        }
        return content;
    } catch (const std::exception& error) {
        throw std::invalid_argument(path.string() + " [" + std::string(name) + "]: " + error.what());
    }
}

const ItemAppearance* ProjectContent::item(std::uint32_t id) const {
    const auto found = std::ranges::find(items, id, &ItemAppearance::item);
    return found != items.end() ? &*found : nullptr;
}

std::optional<std::uint16_t> ProjectContent::weaponAttack(std::uint32_t itemId) const {
    if (!melee) return std::nullopt;
    if (melee->weapon == itemId) return melee->attack;
    const auto* binding = item(itemId);
    return binding ? binding->attack : std::nullopt;
}

const NpcAppearance* ProjectContent::npc(std::uint32_t id) const {
    const auto found = std::ranges::find(npcs, id, &NpcAppearance::npc);
    return found != npcs.end() ? &*found : nullptr;
}

const Placement* ProjectContent::placement(std::string_view key) const {
    const auto found = std::ranges::find(placements, key, &Placement::key);
    return found != placements.end() ? &*found : nullptr;
}

void ProjectContent::validateAssets(const asset::Assets& assets) const {
    const auto require = [&](bool exists, std::string_view type, auto id) {
        if (!exists) throw std::invalid_argument(world + "/" + profile + ": missing native " +
                                                 std::string(type) + " " + std::to_string(id));
    };
    const auto sequence = [&](std::optional<std::uint16_t> id) {
        if (id) require(assets.sequences.contains(*id), "sequence", *id);
    };
    sequence(movement.idle);
    sequence(movement.walk);
    sequence(movement.run);
    const animation::presentation::AnimationPresentationCatalog catalog(animationBindings);
    for (const auto& binding : items) {
        const auto definition = assets.items.find(binding.nativeItem);
        require(bool(definition), "item", binding.nativeItem);
        const auto attack = weaponAttack(binding.item);
        if (binding.groundModel || attack) {
            require(definition->inventoryModelId.has_value(), "inventory model for item", binding.nativeItem);
            require(assets.models.contains(*definition->inventoryModelId), "inventory model", *definition->inventoryModelId);
        }
        if (attack) {
            sequence(attack);
            if (definition->stackable || (definition->wearPosition &&
                    *definition->wearPosition != eld::item::ItemWearPosition::RightHand))
                throw std::invalid_argument("Expected a non-stackable right-hand weapon for native item " +
                                            std::to_string(binding.nativeItem));
            require(definition->maleModelIds.front().has_value(), "male worn model for item", binding.nativeItem);
            for (const auto& parts : {definition->maleModelIds, definition->femaleModelIds})
                for (const auto id : parts)
                    if (id) require(assets.models.contains(*id), "worn model", *id);
        }
        if (binding.woodcuttingTool) {
            const auto profile = catalog.resolveItem(binding.nativeItem, *definition);
            const auto found = std::ranges::find_if(profile.bindings, [](const auto& animation) {
                return animation.action == eld::animation::presentation::AnimationAction::Use &&
                       animation.variant == "Woodcut";
            });
            require(found != profile.bindings.end() && found->sequenceId.has_value(),
                    "woodcutting sequence for item", binding.nativeItem);
            sequence(found->sequenceId);
        }
    }
    for (const auto& binding : npcs) {
        require(assets.npcs.contains(binding.nativeNpc), "NPC", binding.nativeNpc);
        sequence(binding.attack);
        sequence(binding.block);
        sequence(binding.death);
    }
    for (const auto& binding : placements) {
        require(assets.locations.contains(binding.ready), "ready location", binding.ready);
        require(assets.locations.contains(binding.depleted), "depleted location", binding.depleted);
    }
    if (melee) {
        sequence(melee->death);
    }
    if (skilling) {
        require(assets.locations.contains(skilling->fireLocation), "fire location", skilling->fireLocation);
        sequence(skilling->miningSequence);
        sequence(skilling->ignitionSequence);
        sequence(skilling->fireSequence);
    }
    for (const auto id : regions) require(assets.regions.contains(id), "region", id);
}

std::size_t placementOrdinal(const Placement& binding, const world::Region& region) {
    const auto matches = [&](const world::Location& location) {
        return location.id == binding.ready && location.tile == binding.tile &&
            std::ranges::find(binding.shapes, location.shape) != binding.shapes.end() &&
            (!binding.turn || static_cast<std::uint8_t>(location.rotation) == *binding.turn) &&
            (!binding.solid || location.solid) &&
            location.footprintWidth == binding.width && location.footprintLength == binding.length;
    };
    const auto locations = region.locations();
    const auto found = std::ranges::find_if(locations, matches);
    if (found == locations.end() || std::ranges::find_if(found + 1, locations.end(), matches) != locations.end()) {
        throw std::invalid_argument("Expected one native placement for " + binding.key + " in region " +
                                    std::to_string(region.id));
    }
    return (*found).ordinal;
}

}
