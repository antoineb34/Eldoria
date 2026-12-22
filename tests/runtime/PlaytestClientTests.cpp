#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>
#include <utility>

#include "PlaytestControl.h"
#include "world/World.h"

namespace {
using namespace eld;
namespace pt = client::playtest;
using Json = nlohmann::json;

struct Session {
    app::content::ProjectContent project;
    protocol::GameplayTick tick;
    pt::EventLog history;

    Session() {
        project.npcs.push_back({2, 2266});
        project.items = {{5,1277},{6,526}};
        project.melee = app::content::MeleeAppearance{5,386,836};
        tick.world.tick = tick.owner.tick = 44;
        tick.world.players.push_back({7, {3232,3232,0}});
        tick.owner.playerId = 7;
        tick.owner.inventoryRevision = 3;
        tick.owner.inventory[1] = protocol::ItemStackState{5,1};
        tick.combat.emplace();
        tick.combat->owner.playerId = 7;
        tick.combat->owner.equipmentRevision = 9;
        tick.combat->owner.health = {8,10};
        tick.combat->players.push_back({7, 1, 0, {8,10}});
        tick.combat->npcs.push_back({{19,4}, 2, {3231,3232,0}, protocol::Facing::East, 1, {143,150}});
        tick.groundItems.push_back({12,{6,3},{3232,3233,0}});
    }

    pt::Action action(const Json& input) const { return pt::resolveAction(input, tick, project, 0); }

    protocol::GameplayRequest command(const Json& input) const {
        return client::toGameplayRequest(std::get<client::GameplayIntent>(action(input)));
    }
};
}

TEST_CASE("Playtest player actions use server instance IDs and current inventory revisions") {
    Session s;
    CHECK(std::get<protocol::EquipRequest>(s.command({{"action","equip"},{"slot",1}})) ==
          protocol::EquipRequest{0,1,3,9});
    CHECK(std::get<protocol::AttackNpcRequest>(s.command({{"action","attack"},{"npc",19},{"generation",4}})) ==
          protocol::AttackNpcRequest{0,{19,4}});
    CHECK(std::get<protocol::TakeRequest>(s.command({{"action","loot"},{"pile",12}})) ==
          protocol::TakeRequest{0,12});
    CHECK(std::get<protocol::DropRequest>(s.command({{"action","drop"},{"slot",1},{"quantity",1}})) ==
          protocol::DropRequest{0,1,3,1});
    CHECK(std::get<world::TilePosition>(s.action({{"action","walk"},{"x",3234},{"y",3236}})) ==
          world::TilePosition{3234,3236,0});

    CHECK_THROWS(s.action({{"action","equip"},{"slot",1},{"inventory_revision",1}}));
    CHECK_THROWS(s.action({{"action","equip"},{"slot",1},{"equipment_revision",1}}));
    CHECK_THROWS(s.action({{"action","equip"},{"slot",257}}));
    CHECK_THROWS(s.action({{"action","drop"},{"slot",1},{"quantity",0}}));
    CHECK_THROWS(s.action({{"action","attack"},{"npc",2},{"generation",4}}));
    CHECK_THROWS(s.action({{"action","attack"},{"npc",19},{"generation",3}}));
    CHECK_THROWS(s.action({{"action","loot"},{"pile",99}}));
    CHECK_THROWS(s.action({{"action","walk"},{"x",-1},{"y",3236}}));
    CHECK_THROWS(s.action({{"action","walk"},{"x",3234},{"y",3236},{"plane",1}}));
    CHECK_THROWS(s.action({{"action","walk"},{"x",3234.5},{"y",3236}}));
    CHECK_THROWS(s.action({{"action","teleport"}}));
    CHECK_THROWS(s.action({{"action","unequip"},{"slot",3}}));
    s.tick.combat->owner.equipment[3] = protocol::ItemStackState{5,1};
    CHECK(std::get<protocol::UnequipRequest>(s.command({{"action","unequip"},{"slot",3}})) ==
          protocol::UnequipRequest{0,protocol::EquipmentSlot::Weapon,3,9});
    s.tick.combat->npcs.front().phase = protocol::LifePhase::Dying;
    CHECK_THROWS(s.action({{"action","attack"},{"npc",19},{"generation",4}}));
}

TEST_CASE("Manual and agent inventory actions share the complete melee weapon list") {
    Session s;
    s.project.items.push_back({7,8600,false,true,401});
    s.tick.owner.inventory[2] = protocol::ItemStackState{7,1};
    s.tick.owner.inventory[3] = protocol::ItemStackState{6,1};
    s.tick.groundItems.push_back({13,{7,1},{3232,3233,0}});
    s.tick.combat->owner.attack.level = 3;
    CHECK(s.project.weaponAttack(5) == 386);
    CHECK(s.project.weaponAttack(7) == 401);
    CHECK_FALSE(s.project.weaponAttack(6));
    CHECK_FALSE(s.project.weaponAttack(99));
    const auto manual = client::toGameplayUpdate(s.tick, s.project);
    REQUIRE(manual.player.inventory[1]->canWield);
    REQUIRE(manual.player.inventory[2]->canWield);
    CHECK_FALSE(manual.player.inventory[3]->canWield);
    CHECK(manual.player.inventory[2]->cacheItemId == 8600);

    world::World scene;
    const auto view = pt::inspect(s.tick,s.project,scene,s.history,0,2);
    CHECK(view.at("player").at("attack_level") == 3);
    CHECK(view.at("inventory").at(0).at("attack_sequence") == 386);
    CHECK(view.at("inventory").at(1).at("attack_sequence") == 401);
    CHECK(view.at("inventory").at(1).at("can_equip") == true);
    CHECK(view.at("ground_items").at(1).at("ground_model") == true);
    CHECK(view.at("ground_items").at(1).at("native") == 8600);
    CHECK(std::get<protocol::EquipRequest>(s.command({{"action","equip"},{"slot",2}})) ==
          protocol::EquipRequest{0,2,3,9});
    CHECK_THROWS(s.action({{"action","equip"},{"slot",3}}));
    s.tick.combat->owner.equipment[3] = std::exchange(s.tick.owner.inventory[2], std::nullopt);
    s.tick.combat->players.front().weaponItemId = 7;
    const auto worn = pt::inspect(s.tick,s.project,scene,s.history,0,2);
    CHECK(worn.at("equipment").at(0).at("attack_sequence") == 401);
    CHECK(worn.at("player").at("weapon") == 7);
    CHECK(client::toGameplayUpdate(s.tick,s.project).player.combat->equipment[3]->cacheItemId == 8600);
    s.project.melee.reset();
    CHECK_FALSE(client::toGameplayUpdate(s.tick,s.project).player.inventory[1]->canWield);
    CHECK_FALSE(s.project.weaponAttack(7));
}

TEST_CASE("Playtest resource interactions reject stale, depleted and invalid targets") {
    Session s;
    s.tick.objects.push_back({{8,2},1,"oak",{3233,3232,0}});
    CHECK(std::get<protocol::ChopRequest>(s.command({{"action","chop"},{"object",8},{"revision",2}})) ==
          protocol::ChopRequest{0,{8,2}});
    CHECK_THROWS(s.action({{"action","chop"},{"object",8},{"revision",1}}));
    s.tick.objects.front().stage = protocol::ObjectStage::Depleted;
    CHECK_THROWS(s.action({{"action","chop"},{"object",8},{"revision",2}}));

    s.project.skilling = app::content::SkillingAppearance{3,4,5};
    s.tick.skilling.emplace();
    s.tick.skilling->rocks.push_back({{4,2},1,{3233,3233,0}});
    CHECK(std::get<protocol::MineRequest>(s.command({{"action","mine"},{"object",4},{"revision",2}})) ==
          protocol::MineRequest{0,{4,2}});
    s.tick.owner.inventory[0] = protocol::ItemStackState{4,1};
    CHECK(std::get<protocol::LightLogRequest>(s.command({{"action","light"},{"tinderbox_slot",0},{"log_slot",1}})) ==
          protocol::LightLogRequest{0,0,1,3});
    CHECK_THROWS(s.action({{"action","light"},{"tinderbox_slot",1},{"log_slot",0}}));
    CHECK_THROWS(s.action({{"action","cancel"},{"sequence",7}}));
    s.tick.owner.action = {protocol::ActionKind::Chop,protocol::ActionPhase::Working,7};
    CHECK(std::get<protocol::CancelActionRequest>(s.command({{"action","cancel"},{"sequence",7}})) ==
          protocol::CancelActionRequest{0,7});
}

TEST_CASE("Playtest inspection lists confirmed player and nearby effective-plane scene data") {
    Session s;
    world::World scene;
    world::Region::Terrains terrain{world::Terrain(0), world::Terrain(1), world::Terrain(2), world::Terrain(3)};
    auto& bridge = terrain[1].tile({32,32});
    bridge.flags.bridge = true;
    bridge.scenePlane = 0;
    bridge.surface.underlay = 9;
    world::Region region(12850, std::move(terrain),
        {{.id=7199,.tile={3233,3232,0},.sourcePlane=0,.solid=true}});
    region.collision.blockTile({3233,3232,0});
    scene.insertRegion(std::move(region));
    s.tick.combat->npcs.push_back({{20,1}, 2, {3232,3232,1}});
    s.tick.combat->npcs.push_back({{21,1}, 2, {3232,3234,0}});
    const auto view = pt::inspect(s.tick,s.project,scene,s.history,0,1);
    CHECK(view.at("tick") == 44);
    CHECK(view.at("player").at("hp") == 8);
    CHECK(view.at("inventory").at(0).at("native") == 1277);
    CHECK(view.at("inventory").at(0).at("slot") == 1);
    REQUIRE(view.at("npcs").size() == 1);
    CHECK(view.at("npcs").at(0).at("npc") == 19);
    CHECK(view.at("npcs").at(0).at("definition") == 2);
    CHECK(view.at("npcs").at(0).at("native") == 2266);
    CHECK(view.at("ground_items").at(0).at("pile") == 12);
    CHECK(view.at("ground_items").at(0).at("quantity") == 3);
    CHECK(view.at("scenery").at(0).at("native") == 7199);
    REQUIRE(view.at("tiles").size() == 9);
    CHECK(view.at("tiles").at(4).at("layers").at(1).at("underlay") == 9);
    CHECK(view.at("tiles").at(5).at("blocked") == true);
    CHECK_THROWS(pt::inspect(s.tick,s.project,scene,s.history,0,13));
    CHECK_THROWS(pt::inspect(s.tick,s.project,scene,s.history,0,-1));
}

TEST_CASE("Playtest event history distinguishes submissions, outcomes and combat per tab") {
    Session s;
    s.tick.events.emplace_back(protocol::CommandReceipt{44,6,protocol::OutcomeCode::Accepted,6});
    s.tick.events.emplace_back(protocol::ActionOutcome{44,6,protocol::OutcomeCode::WeaponRequired});
    s.tick.combatEvents.emplace_back(protocol::MeleeSwing{44,55,{protocol::CombatActorKind::Npc,19,4},
                {protocol::CombatActorKind::Player,7,1},0,true,2,8});
    s.history.record(s.tick);
    const auto events = s.history.events();
    REQUIRE(events.size() == 3);
    CHECK(events.at(0).at("type") == "receipt");
    CHECK(events.at(1).at("sequence") == 6);
    CHECK(events.at(1).at("outcome") == "weapon_required");
    CHECK(events.at(2).at("damage") == 2);
    CHECK(events.at(2).at("attacker").at("generation") == 4);
    s.tick.combatEvents.clear();
    for (std::uint32_t tick = 45; tick < 175; ++tick) {
        s.tick.events = {protocol::CommandReceipt{tick,tick}};
        s.history.record(s.tick);
    }
    CHECK(s.history.events().size() == 128);
    CHECK(s.history.discardedThrough() == 46);
    CHECK(pt::EventLog{}.events().empty());
}
