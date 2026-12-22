#include "PlaytestControl.h"

#include "apps/content/ContentJson.h"
#include "world/World.h"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <stdexcept>

namespace eld::client::playtest {
namespace {

using app::content::Json;
using app::content::number;
using protocol::GameplayTick;

const protocol::PlayerState& player(const GameplayTick& tick) {
    const auto self = std::ranges::find(tick.world.players, tick.owner.playerId,
                                        &protocol::PlayerState::playerId);
    if (self == tick.world.players.end()) throw std::runtime_error("Missing player in confirmed tick");
    return *self;
}

template<typename Tile>
Json position(const Tile& tile) {
    return Json::array({tile.x, tile.y, tile.plane});
}

const char* phaseName(protocol::LifePhase phase) {
    switch (phase) {
        case protocol::LifePhase::Alive: return "alive";
        case protocol::LifePhase::Dying: return "dying";
        case protocol::LifePhase::WaitingRespawn: return "waiting_respawn";
    }
    return "unknown";
}

Json actor(const protocol::CombatActorRef& ref) {
    return {{"kind", ref.kind == protocol::CombatActorKind::Npc ? "npc" : "player"},
            {"id", ref.id}, {"generation", ref.generation}};
}

const char* outcomeName(protocol::OutcomeCode code) {
    // Indexed by the wire values in InteractionPackets.h.
    constexpr std::array names{
        "accepted", "completed", "already_active", "duplicate", "invalid_sequence", "unknown_player",
        "invalid_walk", "stale_target", "target_unavailable", "wrong_plane", "no_route", "interrupted_route",
        "tree_level_required", "axe_required", "axe_level_required", "inventory_full", "cancelled", "replaced",
        "stale_inventory", "invalid_slot", "invalid_quantity", "ground_capacity", "stale_equipment",
        "not_equippable", "equipment_level_required", "weapon_required", "actor_dead", "interrupted_by_combat",
        "mining_level_required", "pickaxe_required", "pickaxe_level_required", "firemaking_level_required",
        "invalid_firemaking_items", "firemaking_tile_unavailable", "fire_capacity"
    };
    static_assert(names.size() == std::size_t(protocol::OutcomeCode::FireCapacity) + 1);
    return names.at(std::size_t(code));
}

Json describe(const protocol::CommandReceipt& e) {
    return {{"tick", e.tick}, {"type", "receipt"}, {"sequence", e.sequence},
            {"action_sequence", e.actionSequence}, {"outcome", outcomeName(e.outcome)}};
}

Json describe(const protocol::ActionOutcome& e) {
    return {{"tick", e.tick}, {"type", "outcome"}, {"sequence", e.actionSequence},
            {"outcome", outcomeName(e.outcome)}};
}

Json describe(const protocol::MeleeSwing& e) {
    return {{"tick", e.tick}, {"type", "swing"}, {"serial", e.serial}, {"attacker", actor(e.attacker)},
            {"target", actor(e.target)}, {"weapon", e.weaponItemId}, {"accurate", e.accurate},
            {"damage", e.appliedDamage}, {"hp_after", e.targetHealthAfter}};
}

Json describe(const protocol::LifeChanged& e) {
    return {{"tick", e.tick}, {"type", "life"}, {"actor", actor(e.actor)},
            {"phase", phaseName(e.phase)}, {"tile", position(e.tile)}};
}

std::uint32_t activeSequence(const GameplayTick& tick, std::uint32_t skillingSequence) {
    return tick.owner.action.sequence ? tick.owner.action.sequence : skillingSequence;
}

void expectRevision(const Json& input, const char* field, std::uint64_t actual) {
    if (number(input, field, actual) != actual)
        throw std::invalid_argument(std::string("Stale ") + field + ". Inspect the tab again.");
}

Json item(const protocol::ItemStackState& stack, const app::content::ProjectContent& project) {
    Json result{{"item", stack.itemId}, {"quantity", stack.quantity}};
    if (const auto* binding = project.item(stack.itemId)) {
        result["native"] = binding->nativeItem;
        result["ground_model"] = binding->groundModel;
    }
    if (const auto sequence = project.weaponAttack(stack.itemId)) result["attack_sequence"] = *sequence;
    return result;
}

void addMap(Json& result, const world::World& world, protocol::Tile center, int radius) {
    auto& tiles = result["tiles"] = Json::array();
    auto& scenery = result["scenery"] = Json::array();
    constexpr std::size_t maxScenery = 1024;
    result["scenery_truncated"] = false;
    constexpr std::array directions{"N","NE","E","SE","S","SW","W","NW"};
    constexpr std::array dx{0,1,1,1,0,-1,-1,-1}, dy{1,1,0,-1,-1,-1,0,1};
    for (int y = center.y - radius; y <= center.y + radius; ++y) {
        for (int x = center.x - radius; x <= center.x + radius; ++x) {
            const world::TilePosition pos{x,y,center.plane};
            const auto* region = world.regionAt(pos);
            if (!region) {
                tiles.push_back({{"tile", position(pos)}, {"loaded", false}});
                continue;
            }
            Json row{{"tile", position(pos)}, {"loaded", true}, {"region", region->id},
                     {"blocked", region->collision.blocked(pos)}};
            auto& exits = row["exits"] = Json::array();
            for (std::size_t i = 0; i < directions.size(); ++i) {
                if (world.canMove(pos, {x + dx[i], y + dy[i], pos.plane})) exits.push_back(directions[i]);
            }
            // A bridge can put two source layers on the same movement plane.
            auto& layers = row["layers"] = Json::array();
            for (int layer = 0; layer < int(world::Region::PlaneCount); ++layer) {
                const world::TerrainLayerPosition source{x,y,layer};
                const auto& tile = region->tile(source);
                if (tile.scenePlane != center.plane) continue;
                Json surface{{"source_plane", layer}, {"bridge", tile.flags.bridge},
                             {"height", region->cornerHeights(source).average()}};
                if (tile.surface.underlay) surface["underlay"] = *tile.surface.underlay;
                if (tile.surface.overlay) surface["overlay"] = *tile.surface.overlay;
                layers.push_back(std::move(surface));
                for (const auto& location : tile.locations) {
                    if (location.tile.plane != pos.plane) continue;
                    if (scenery.size() >= maxScenery) {
                        result["scenery_truncated"] = true;
                        break;
                    }
                    scenery.push_back({{"native", location.id}, {"tile", position(location.tile)},
                        {"region", region->id}, {"source_plane", layer}, {"ordinal", location.ordinal},
                        {"shape", location.shape}, {"rotation", int(location.rotation)}, {"solid", location.solid},
                        {"width", location.footprintWidth}, {"length", location.footprintLength}});
                }
            }
            tiles.push_back(std::move(row));
        }
    }
}

} // namespace

void EventLog::record(const GameplayTick& tick) {
    for (const auto& e : tick.events) recent_.emplace_back(e);
    for (const auto& e : tick.combatEvents) recent_.emplace_back(e);
    while (recent_.size() > 128) {
        discardedThrough_ = std::visit([](const auto& event) {
            return std::visit([](const auto& value) { return value.tick; }, event);
        }, recent_.front());
        recent_.pop_front();
    }
}

Json EventLog::events() const {
    auto result = Json::array();
    for (const auto& event : recent_) {
        result.push_back(std::visit([](const auto& e) {
            return std::visit([](const auto& value) { return describe(value); }, e);
        }, event));
    }
    return result;
}

Action resolveAction(const Json& input, const GameplayTick& tick,
                     const app::content::ProjectContent& project, std::uint32_t skillingSequence) {
    const auto action = input.at("action").get<std::string>();
    const auto origin = player(tick).tile;
    const auto inventory = tick.owner.inventoryRevision;
    if (action == "walk") {
        world::TilePosition destination{number<int>(input, "x"), number<int>(input, "y"),
                                        number<int>(input, "plane", origin.plane)};
        if (destination.x < 0 || destination.y < 0 || destination.x >= 16384 || destination.y >= 16384)
            throw std::invalid_argument("Walk requires absolute tile coordinates in 0..16383");
        if (destination.plane != origin.plane)
            throw std::invalid_argument("Cannot walk to another plane");
        if (destination.x == origin.x && destination.y == origin.y)
            throw std::invalid_argument("Already at the requested tile");
        return destination;
    }
    if (action == "attack") {
        const NpcRef target{number<std::uint32_t>(input,"npc"), number<std::uint32_t>(input,"generation")};
        if (!project.melee || !tick.combat || !std::ranges::any_of(tick.combat->npcs, [&](const auto& npc) {
                return npc.ref.id == target.id && npc.ref.generation == target.generation &&
                    npc.phase == protocol::LifePhase::Alive && npc.tile.plane == origin.plane;
            }))
            throw std::invalid_argument("No living NPC with this instance and generation on the current plane");
        return AttackIntent{target};
    }
    if (action == "loot") {
        const auto id = number<std::uint32_t>(input, "pile");
        const auto it = std::ranges::find(tick.groundItems, id, &protocol::GroundItemState::groundItemId);
        if (it == tick.groundItems.end() || it->tile.plane != origin.plane)
            throw std::invalid_argument("Ground pile no longer visible");
        return TakeIntent{id};
    }
    if (action == "cancel") {
        const auto sequence = number<std::uint32_t>(input, "sequence");
        if (!sequence || sequence != activeSequence(tick, skillingSequence))
            throw std::invalid_argument("No matching active interaction");
        return CancelIntent{sequence};
    }
    if (action == "chop" || action == "mine") {
        const ObjectRef target{number<std::uint32_t>(input, "object"), number<std::uint64_t>(input,"revision")};
        const auto ready = [&](const auto& site) {
            return site.ref.id == target.id && site.ref.revision == target.revision &&
                   site.stage == protocol::ObjectStage::Ready && site.anchor.plane == origin.plane;
        };
        if (action == "chop" && std::ranges::any_of(tick.objects, ready)) return ChopIntent{target};
        if (action == "mine" && project.skilling && tick.skilling &&
            std::ranges::any_of(tick.skilling->rocks, ready)) return MineIntent{target};
        throw std::invalid_argument("Object is unavailable or its revision has changed");
    }
    expectRevision(input, "inventory_revision", inventory);
    if (action == "light") {
        const auto tool = number<std::uint8_t>(input,"tinderbox_slot");
        const auto logs = number<std::uint8_t>(input,"log_slot");
        const auto contains = [&](std::size_t slot, std::uint32_t expected) {
            return slot < tick.owner.inventory.size() && tick.owner.inventory[slot] &&
                   tick.owner.inventory[slot]->itemId == expected;
        };
        if (!project.skilling || !tick.skilling || tool == logs ||
            !contains(tool, project.skilling->ignitionTool) || !contains(logs, project.skilling->fuelItem))
            throw std::invalid_argument("Select a tinderbox and log in the current inventory");
        return LightLogIntent{tool, logs, inventory};
    }
    if (action != "drop" && action != "equip" && action != "unequip")
        throw std::invalid_argument("Unknown player action");
    const auto slot = number<std::uint8_t>(input, "slot");
    if (action != "unequip" && (slot >= tick.owner.inventory.size() || !tick.owner.inventory[slot]))
        throw std::invalid_argument("Inventory slot is empty or out of bounds");
    if (action == "drop") {
        const auto quantity = number<std::uint32_t>(input, "quantity");
        if (!quantity || quantity > tick.owner.inventory[slot]->quantity)
            throw std::invalid_argument("Invalid drop quantity");
        return DropIntent{slot, inventory, quantity};
    }
    if (!project.melee || !tick.combat) throw std::invalid_argument("This profile has no equipment");
    const auto& gear = tick.combat->owner;
    expectRevision(input, "equipment_revision", gear.equipmentRevision);
    if (action == "unequip") {
        if (slot != std::uint8_t(EquipmentSlot::Weapon) || !gear.equipment[slot])
            throw std::invalid_argument("No equipped weapon in this slot");
        return UnequipIntent{EquipmentSlot::Weapon, inventory, gear.equipmentRevision};
    }
    if (!project.weaponAttack(tick.owner.inventory[slot]->itemId))
        throw std::invalid_argument("The item is not wieldable in this profile");
    return EquipIntent{slot, inventory, gear.equipmentRevision};
}

Json inspect(const GameplayTick& tick, const app::content::ProjectContent& project,
             const world::World& world, const EventLog& history,
             std::uint32_t skillingSequence, int radius) {
    if (radius < 0 || radius > 12) throw std::invalid_argument("Inspection radius must be 0..12");
    const auto& self = player(tick);
    const auto nearby = [&](protocol::Tile tile) {
        return tile.plane == self.tile.plane && std::abs(int(tile.x) - self.tile.x) <= radius &&
               std::abs(int(tile.y) - self.tile.y) <= radius;
    };
    constexpr std::array walks{"none","accepted","rejected","interrupted"};
    constexpr std::array interactions{"none","chop","loot","attack"};
    constexpr std::array phases{"idle","approaching","working"};
    const auto& action = tick.owner.action;
    Json result{
        {"tick", tick.world.tick}, {"radius", radius}, {"events_since", history.discardedThrough()},
        {"events", history.events()}, {"inventory_revision", tick.owner.inventoryRevision},
        {"inventory", Json::array()}, {"equipment", Json::array()}, {"npcs", Json::array()},
        {"ground_items", Json::array()}, {"objects", Json::array()},
        {"player", {{"id", self.playerId}, {"tile", position(self.tile)}, {"facing", int(self.facing)},
                    {"walk", {{"sequence", tick.world.lastWalkSequence},
                              {"outcome", walks.at(std::size_t(tick.world.walkOutcome))},
                              {"steps", tick.world.stepsTaken}}},
                    {"action", {{"sequence", activeSequence(tick, skillingSequence)},
                        {"kind", skillingSequence && !action.sequence ? "skilling" : interactions.at(std::size_t(action.kind))},
                        {"phase", skillingSequence && !action.sequence ? "active" : phases.at(std::size_t(action.phase))}}}}}
    };
    for (std::size_t slot = 0; slot < tick.owner.inventory.size(); ++slot) {
        if (const auto& stack = tick.owner.inventory[slot]) {
            auto held = item(*stack, project);
            held["slot"] = slot;
            held["can_equip"] = tick.combat && project.weaponAttack(stack->itemId);
            result["inventory"].push_back(std::move(held));
        }
    }
    if (tick.combat) {
        const auto& combat = *tick.combat;
        const auto& owner = combat.owner;
        result["equipment_revision"] = owner.equipmentRevision;
        auto& me = result["player"];
        me["hp"] = owner.health.current;
        me["max_hp"] = owner.health.maximum;
        me["attack_level"] = owner.attack.level;
        me["strength_level"] = owner.strength.level;
        me["defence_level"] = owner.defence.level;
        for (const auto& status : combat.players) {
            if (status.playerId != self.playerId) continue;
            me["generation"] = status.generation;
            me["weapon"] = status.weaponItemId;
            me["phase"] = phaseName(status.phase);
        }
        for (std::size_t slot = 0; slot < owner.equipment.size(); ++slot) {
            if (const auto& stack = owner.equipment[slot]) {
                auto worn = item(*stack, project);
                worn["slot"] = slot;
                result["equipment"].push_back(std::move(worn));
            }
        }
        for (const auto& npc : combat.npcs) {
            if (!nearby(npc.tile)) continue;
            Json actor{{"npc", npc.ref.id}, {"generation", npc.ref.generation},
                       {"definition", npc.definitionId}, {"tile", position(npc.tile)},
                       {"facing", int(npc.facing)}, {"size", npc.size},
                       {"hp", npc.health.current}, {"max_hp", npc.health.maximum},
                       {"phase", phaseName(npc.phase)}};
            if (const auto native = nativeNpc(project, npc.definitionId)) actor["native"] = *native;
            result["npcs"].push_back(std::move(actor));
        }
    }
    for (const auto& pile : tick.groundItems) {
        if (!nearby(pile.tile)) continue;
        auto pickup = item(pile.stack, project);
        pickup["pile"] = pile.groundItemId;
        pickup["tile"] = position(pile.tile);
        result["ground_items"].push_back(std::move(pickup));
    }
    const auto addSite = [&](const auto& site, const char* operation) {
        if (!nearby(site.anchor)) return;
        const bool ready = site.stage == protocol::ObjectStage::Ready;
        Json object{{"object", site.ref.id}, {"revision", site.ref.revision}, {"ready", ready},
                    {"tile", position(site.anchor)}, {"width", site.width}, {"length", site.length},
                    {"action", operation}};
        if (const auto* binding = project.placement(site.placementKey))
            object["native"] = ready ? binding->ready : binding->depleted;
        result["objects"].push_back(std::move(object));
    };
    for (const auto& site : tick.objects) addSite(site, "chop");
    if (tick.skilling) {
        for (const auto& rock : tick.skilling->rocks) addSite(rock, "mine");
        auto& fires = result["fires"] = Json::array();
        for (const auto& fire : tick.skilling->fires)
            if (nearby(fire.tile))
                fires.push_back({{"id", fire.id}, {"tile", position(fire.tile)}, {"expiry", fire.expiryTick}});
    }
    addMap(result, world, self.tile, radius);
    return result;
}

} // namespace eld::client::playtest
