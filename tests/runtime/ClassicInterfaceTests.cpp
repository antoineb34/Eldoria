#include "../support/CompatibilityProfiles.h"
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "GameplayInterfaceAdapter.h"
#include "../support/legacy_gameplay/OakwatchMelee.h"
#include "../support/legacy_gameplay/StarterMining.h"
#include "Opcodes.h"
#include "PacketDecoder.h"
#include "interface/ClassicLayout.h"
#include "interface/ContextMenu.h"

using eld::client::CanvasTransform;
using eld::client::ClassicLayout;
using eld::client::InterfaceRect;

TEST_CASE("Classic canvas maps logical coordinates once on a high DPI drawable") {
    const ClassicLayout layout;
    CanvasTransform transform;
    transform.resize(765, 503, 1530, 1006);
    REQUIRE(transform.drawable(layout.world) == InterfaceRect{8, 8, 1024, 668});
    const auto pick = transform.viewportPixel(layout.world, transform.windowToDrawable({260, 171}));
    REQUIRE(pick);
    CHECK(pick->x == 512);
    CHECK(pick->y == 334);
    CHECK_FALSE(transform.viewportPixel(layout.world, transform.windowToDrawable({516, 171})));
    CHECK_FALSE(transform.viewportPixel(layout.world, transform.windowToDrawable({260, 338})));
}

TEST_CASE("Classic canvas keeps viewport and panel edges aligned when letterboxed") {
    const ClassicLayout layout;
    CanvasTransform transform;
    transform.resize(1200, 650, 1200, 650);
    const auto world = transform.drawable(layout.world);
    CHECK(world == InterfaceRect{221, 77, 512, 334});
    CHECK_FALSE(transform.viewportPixel(layout.world, {0, 0}));
    CHECK_FALSE(transform.viewportPixel(layout.world, {float(world.x - 1), float(world.y)}));
    const auto topLeft = transform.viewportPixel(layout.world, {float(world.x), float(world.y)});
    REQUIRE(topLeft);
    CHECK(topLeft->x == 0);
    CHECK(topLeft->y == 0);
    CHECK(transform.drawable(layout.sidebar).contains(
        transform.windowToDrawable({float(transform.drawable(layout.sidebar).x),
                                    float(transform.drawable(layout.sidebar).y)})));
}

TEST_CASE("A visible context menu consumes dismissals without selecting a row") {
    using namespace eld::client;
    const ClassicLayout layout;
    CanvasTransform transform;
    transform.resize(765, 503, 1530, 1006);
    ContextMenu menu;

    const auto openMenu = [&] {
        menu.open({515, 337}, layout.world, 110, {
            {"Run here", WalkSelection{{3232, 3233, 0}}},
            {"Cancel", std::monostate{}},
        });
    };
    openMenu();
    const auto bounds = menu.bounds();
    CHECK(bounds.x + bounds.width <= layout.world.x + layout.world.width);
    CHECK(bounds.y + bounds.height <= layout.world.y + layout.world.height);

    const auto outside = menu.click(transform, transform.windowToDrawable({554, 210}), true);
    REQUIRE(outside);
    CHECK(std::holds_alternative<std::monostate>(*outside));
    CHECK_FALSE(menu.visible());
    CHECK_FALSE(menu.click(transform, transform.windowToDrawable({554, 210}), true));

    openMenu();
    const auto row = transform.drawable(menu.row(0));
    const InterfacePoint inside{float(row.x), float(row.y)};
    const auto secondary = menu.click(transform, inside, false);
    REQUIRE(secondary);
    CHECK(std::holds_alternative<std::monostate>(*secondary));

    openMenu();
    const auto selection = menu.click(transform, inside, true);
    REQUIRE(selection);
    const auto* walk = std::get_if<WalkSelection>(&*selection);
    REQUIRE(walk);
    CHECK(walk->destination == eld::world::TilePosition{3232, 3233, 0});
    CHECK_FALSE(menu.visible());
}

TEST_CASE("Drop intent uses the captured slot revision and the exact confirmed amount") {
    using namespace eld::client;
    ConfirmedPlayerView state;
    constexpr std::uint64_t revision = 0x1'0000'000c;
    state.inventoryRevision = revision;
    state.inventory[27] = InventoryStack{995, 80'000};
    const DropIntent original{27, revision, 80'000};
    CHECK(isCurrent(original, state));

    state.inventoryRevision = 13;
    state.inventory[27] = InventoryStack{1511, 1};
    CHECK_FALSE(isCurrent(original, state));
    CHECK_FALSE(isCurrent(DropIntent{27, 13, 2}, state));
    CHECK_FALSE(isCurrent(DropIntent{28, 13, 1}, state));
    CHECK_FALSE(isCurrent(DropIntent{27, 13, 0}, state));
    CHECK_FALSE(isCurrent(original, std::nullopt));
}

TEST_CASE("Confirmed melee state drives equipment, skill and combat presentation") {
    using namespace eld;
    using namespace eld::client;
    using namespace eld::app::oakwatch::melee;
    protocol::GameplayTick tick;
    constexpr std::uint64_t inventoryRevision = 0x1'0000'000c;
    constexpr std::uint64_t equipmentRevision = 0x2'0000'000d;
    tick.owner.tick = 7;
    tick.owner.inventoryRevision = inventoryRevision;
    tick.owner.inventory[1] = protocol::ItemStackState{BronzeSword, 1};
    auto& combat = tick.combat.emplace();
    combat.owner.playerId = 42;
    combat.owner.equipmentRevision = equipmentRevision;
    combat.owner.health = {6, 10};
    combat.owner.attack = {540, 2};
    combat.owner.hitpoints = {18, 10};
    combat.npcs.push_back({{5, 7}, Goblin});
    const protocol::CombatActorRef player{protocol::CombatActorKind::Player, 42, 1};
    const protocol::CombatActorRef goblin{protocol::CombatActorKind::Npc, 5, 7};
    tick.combatEvents.push_back(protocol::MeleeSwing{7, 1, player, goblin, BronzeSword, true, 4, 0});
    tick.combatEvents.push_back(protocol::MeleeSwing{7, 2, goblin, player, 0, false, 0, 6});

    CHECK(eld::test::meleeProfile().compatibilityId == CompatibilityId);
    CHECK(eld::test::meleeProfile().melee.has_value());
    const auto woodcutting = toGameplayUpdate(tick, eld::test::oakwatchProfile());
    CHECK_FALSE(woodcutting.player.combat);
    CHECK_FALSE(woodcutting.player.inventory[1]->canWield);
    CHECK(woodcutting.combatFeedback.empty());

    auto confirmed = toGameplayUpdate(tick, eld::test::meleeProfile());
    REQUIRE(confirmed.player.combat);
    CHECK(confirmed.player.combat->currentHealth == 6);
    CHECK(confirmed.player.combat->maximumHealth == 10);
    CHECK(confirmed.player.combat->attack.level == 2);
    CHECK(confirmed.player.combat->attack.xpTenths == 540);
    CHECK(confirmed.player.combat->hitpoints.xpTenths == 18);
    CHECK(confirmed.player.inventory[1]->cacheItemId == NativeBronzeSword);
    REQUIRE(confirmed.combatFeedback.size() == 3);
    CHECK(confirmed.combatFeedback[0].kind == CombatFeedback::Kind::Hit);
    CHECK(confirmed.combatFeedback[0].npcDefinition == NativeGoblin);
    CHECK(confirmed.combatFeedback[0].damage == 4);
    CHECK(confirmed.combatFeedback[1].kind == CombatFeedback::Kind::DefeatedNpc);
    CHECK(confirmed.combatFeedback[2].kind == CombatFeedback::Kind::Avoided);

    const EquipIntent wield{1, inventoryRevision, equipmentRevision};
    CHECK(isCurrentEquipment(wield, confirmed.player));
    CHECK(std::get<protocol::EquipRequest>(toGameplayRequest(wield)) ==
          protocol::EquipRequest{0, 1, inventoryRevision, equipmentRevision});
    CHECK(std::get<protocol::AttackNpcRequest>(toGameplayRequest(AttackIntent{{5, 7}})) ==
          protocol::AttackNpcRequest{0, {5, 7}});

    combat.owner.equipmentRevision++;
    constexpr auto weaponSlot = static_cast<std::size_t>(EquipmentSlot::Weapon);
    combat.owner.equipment[weaponSlot] = protocol::ItemStackState{BronzeSword, 1};
    confirmed = toGameplayUpdate(tick, eld::test::meleeProfile());
    CHECK_FALSE(isCurrentEquipment(wield, confirmed.player));
    const UnequipIntent remove{EquipmentSlot::Weapon, inventoryRevision, equipmentRevision + 1};
    CHECK(isCurrentEquipment(remove, confirmed.player));
    CHECK(std::get<protocol::UnequipRequest>(toGameplayRequest(remove)) ==
          protocol::UnequipRequest{0, protocol::EquipmentSlot::Weapon, inventoryRevision, equipmentRevision + 1});
    confirmed.player.inventoryRevision++;
    CHECK_FALSE(isCurrentEquipment(remove, confirmed.player));
}

TEST_CASE("Classic Use normalizes the confirmed tinderbox and log pair in either order") {
    using namespace eld::client;
    ConfirmedPlayerView owner;
    owner.skilling.emplace().firemakingItems = FiremakingItems{590, 1511};
    owner.inventoryRevision = 0x1'0000'0001;
    owner.inventory[3] = InventoryStack{590, 1};
    owner.inventory[18] = InventoryStack{1511, 2};
    const UseItemSelection tinderbox{3, owner.inventoryRevision, 590};
    const UseItemSelection logs{18, owner.inventoryRevision, 1511};
    const auto fromTinderbox = lightLogWith(tinderbox, 18, owner);
    const auto fromLogs = lightLogWith(logs, 3, owner);
    REQUIRE(fromTinderbox);
    REQUIRE(fromLogs);
    for (const auto& light : {*fromTinderbox, *fromLogs}) {
        CHECK(light.tinderboxSlot == 3);
        CHECK(light.logSlot == 18);
        CHECK(light.inventoryRevision == owner.inventoryRevision);
        CHECK(isCurrent(light, owner));
    }
    CHECK_FALSE(lightLogWith(logs, 18, owner));
    CHECK_FALSE(lightLogWith(logs, 28, owner));
    auto changed = owner;
    ++changed.inventoryRevision;
    CHECK_FALSE(isCurrent(tinderbox, changed));
    CHECK_FALSE(lightLogWith(tinderbox, 18, changed));
    CHECK_FALSE(isCurrent(*fromLogs, changed));
    changed = owner;
    changed.inventory[18] = InventoryStack{1511, 0};
    CHECK_FALSE(isCurrent(*fromTinderbox, changed));
    changed.inventory[18] = InventoryStack{590, 1};
    CHECK_FALSE(isCurrent(*fromTinderbox, changed));
    owner.skilling.reset();
    CHECK_FALSE(isCurrent(tinderbox, owner));
    CHECK_FALSE(isCurrent(*fromLogs, owner));
}

TEST_CASE("Classic Use menu supports dismissal and a fresh retry after the bag changes", "[classic-use]") {
    using namespace eld::client;
    ConfirmedPlayerView owner;
    owner.skilling.emplace().firemakingItems = FiremakingItems{590, 1511};
    owner.inventoryRevision = 40;
    owner.inventory[2] = InventoryStack{590, 1};
    owner.inventory[5] = InventoryStack{1511, 1};

    const ClassicLayout layout;
    CanvasTransform transform;
    const auto scale = GENERATE(1, 2);
    if (scale == 1) {
        transform.resize(765, 503, 765, 503);
    } else {
        transform.resize(1670, 1077, 1670, 1077);
    }
    const bool tinderboxFirst = GENERATE(true, false);
    const std::uint8_t first = tinderboxFirst ? 2 : 5;
    const std::uint8_t second = tinderboxFirst ? 5 : 2;
    ContextMenu menu;
    const auto openUse = [&] {
        menu.open({600, 230}, layout.sidebar, 80,
                  {{"Use", UseItemSelection{first, owner.inventoryRevision,
                                           *owner.inventory[first]->cacheItemId}}});
    };
    const auto chooseUse = [&] {
        const auto row = transform.drawable(menu.row(0));
        return menu.click(transform, {float(row.x + 1), float(row.y + 1)}, true);
    };

    openUse();
    const auto dismissed = menu.click(transform, {0, 0}, true);
    REQUIRE(dismissed);
    CHECK(std::holds_alternative<std::monostate>(*dismissed));
    CHECK_FALSE(menu.visible());

    openUse();
    const auto picked = chooseUse();
    REQUIRE(picked);
    const auto* captured = std::get_if<UseItemSelection>(&*picked);
    REQUIRE(captured);
    CHECK(isCurrent(*captured, owner));

    ++owner.inventoryRevision;
    CHECK_FALSE(isCurrent(*captured, owner));
    CHECK_FALSE(lightLogWith(*captured, second, owner));

    openUse();
    const auto retried = chooseUse();
    REQUIRE(retried);
    const auto* fresh = std::get_if<UseItemSelection>(&*retried);
    REQUIRE(fresh);
    const auto light = lightLogWith(*fresh, second, owner);
    REQUIRE(light);
    CHECK(light->tinderboxSlot == 2);
    CHECK(light->logSlot == 5);
    CHECK(light->inventoryRevision == 41);
}

TEST_CASE("Classic Mine keeps a captured Copper rock revision and refuses a stale or depleted pick") {
    using namespace eld::client;
    constexpr std::uint64_t revision = 0x1'0000'0002;
    const RockTarget ready{{5, revision}, 2090, true};
    std::vector<RockTarget> rocks{ready};
    const auto mine = mineIntent(ready, rocks);
    REQUIRE(mine);
    CHECK(mine->rock.id == 5);
    CHECK(mine->rock.revision == revision);
    rocks[0] = RockTarget{{5, revision + 1}, 450, false};
    CHECK_FALSE(isCurrent(*mine, rocks));
    CHECK_FALSE(mineIntent(rocks[0], rocks));
    rocks[0] = RockTarget{{5, revision + 2}, 2090, true};
    CHECK_FALSE(isCurrent(*mine, rocks));
    CHECK_FALSE(mineIntent(ready, rocks));
    CHECK(mineIntent(rocks[0], rocks).has_value());
    CHECK_FALSE(isCurrent(*mine, {}));
}

TEST_CASE("Copper coverage accepts only keyed native sites and rejects depleted picks")
{
    using namespace eld::app::starter;
    using namespace eld::client;
    namespace wire = eld::protocol;
    eld::game::GameplayContent content;
    addMining(content);
    REQUIRE(content.rockSpawns.size() == 9);
    CHECK(content.rockSpawns.front().anchor == CopperAnchor);
    CHECK(content.pickaxe->item == BronzePickaxe);

    wire::SkillingView view;
    for (std::size_t index = 0; index < CopperSites.size(); ++index) {
        const auto& site = CopperSites[index];
        const auto& spawn = content.rockSpawns[index];
        CHECK(spawn.placementKey == site.key);
        CHECK(spawn.anchor == site.anchor);
        const auto id = static_cast<std::uint32_t>(index + 1);
        view.rocks.push_back({{id, 1}, static_cast<std::uint32_t>(spawn.rock),
            {static_cast<std::uint16_t>(spawn.anchor.x), static_cast<std::uint16_t>(spawn.anchor.y), 0},
            1, 1, wire::ObjectStage::Ready, spawn.placementKey});
        const auto ready = pickConfirmedRock(eld::test::skillingProfile(), view, {id, 1});
        REQUIRE(ready);
        CHECK(ready->cacheDefinitionId == site.readyLocation);
        REQUIRE(mineIntent(*ready, {*ready}));

        view.rocks.back().stage = wire::ObjectStage::Depleted;
        view.rocks.back().ref.revision = 2;
        CHECK_FALSE(pickConfirmedRock(eld::test::skillingProfile(), view, {id, 1}));
        const auto depleted = pickConfirmedRock(eld::test::skillingProfile(), view, {id, 2});
        REQUIRE(depleted);
        CHECK(depleted->cacheDefinitionId == site.depletedLocation);
        CHECK_FALSE(mineIntent(*depleted, {*depleted}));
    }

    // Even a real key cannot authorize a visually similar native boulder.
    auto decorative = view.rocks.front();
    decorative.anchor = {3277, 3366, 0};
    CHECK_FALSE(configuredRockTarget(eld::test::skillingProfile(), decorative));
    decorative.anchor = view.rocks.front().anchor;
    decorative.placementKey = "unregistered-copper";
    CHECK_FALSE(configuredRockTarget(eld::test::skillingProfile(), decorative));
}

TEST_CASE("Confirmed skilling rejection leaves the replacement action and owner XP intact") {
    using namespace eld::client;
    std::optional<std::uint32_t> tick;
    std::optional<ConfirmedPlayerView> player;
    std::vector<RockTarget> rocks;

    ConfirmedGameplayUpdate first{};
    first.tick = 20;
    first.player.activeInteraction = 11;
    first.player.skilling = ConfirmedSkillingView{{1, 175}, {1, 400}};
    REQUIRE(acceptGameplayState(first, tick, player, rocks));

    auto replacement = first;
    replacement.tick = 21;
    replacement.player.activeInteraction = 12;
    replacement.outcomes = {GameplayOutcome::Replaced};
    REQUIRE(acceptGameplayState(replacement, tick, player, rocks));

    auto rejection = replacement;
    rejection.tick = 22;
    rejection.outcomes = {GameplayOutcome::StaleInventory, GameplayOutcome::TargetUnavailable};
    REQUIRE(acceptGameplayState(rejection, tick, player, rocks));
    REQUIRE(player);
    REQUIRE(player->skilling);
    CHECK(player->activeInteraction == 12);
    CHECK(player->skilling->mining.xpTenths == 175);
    CHECK(player->skilling->firemaking.xpTenths == 400);
    CHECK_FALSE(acceptGameplayState(rejection, tick, player, rocks));
    CHECK_FALSE(acceptGameplayState(first, tick, player, rocks));
    CHECK(player->activeInteraction == 12);
}

TEST_CASE("Stock skilling requests retain the exact picked and selected revisions") {
    using namespace eld::client;
    namespace wire = eld::protocol;
    wire::SkillingView view;
    constexpr std::uint64_t revision = 0x1'2345'6789;
    view.rocks.push_back({{9, revision}, 1, {3286, 3361, 0}, 1, 1,
                          wire::ObjectStage::Ready, eld::app::starter::CopperPlacementKey});
    CHECK_FALSE(pickConfirmedRock(eld::test::skillingProfile(), view, {9, revision - 1}));
    const auto picked = pickConfirmedRock(eld::test::skillingProfile(), view, {9, revision});
    REQUIRE(picked);
    const auto mine = mineIntent(*picked, {*picked});
    REQUIRE(mine);
    CHECK(std::get<wire::MineRequest>(toGameplayRequest(*mine)) == wire::MineRequest{0, {9, revision}});
    ++view.rocks.front().ref.revision;
    view.rocks.front().stage = wire::ObjectStage::Depleted;
    const auto depleted = pickConfirmedRock(eld::test::skillingProfile(), view, {9, revision + 1});
    REQUIRE(depleted);
    CHECK_FALSE(mineIntent(*depleted, {*depleted}));
    CHECK_FALSE(isCurrent(*mine, {*depleted}));

    ConfirmedPlayerView owner;
    owner.skilling.emplace().firemakingItems = FiremakingItems{590, 1511};
    owner.inventoryRevision = 0x2'0000'0001;
    owner.inventory[2] = InventoryStack{590, 1};
    owner.inventory[5] = InventoryStack{1511, 1};
    for (const auto& light : {lightLogWith({2, owner.inventoryRevision, 590}, 5, owner),
                              lightLogWith({5, owner.inventoryRevision, 1511}, 2, owner)}) {
        REQUIRE(light);
        CHECK(std::get<wire::LightLogRequest>(toGameplayRequest(*light)) ==
              wire::LightLogRequest{0, 2, 5, owner.inventoryRevision});
        auto changed = owner;
        ++changed.inventoryRevision;
        CHECK_FALSE(isCurrent(*light, changed));
    }
}

namespace {
    eld::protocol::GameplayTick skillingTick(std::uint32_t tick, std::uint32_t owner) {
        eld::protocol::GameplayTick result;
        result.world.tick = result.owner.tick = result.actors.tick = tick;
        result.world.players = {{1, {3286, 3363, 0}}, {2, {3286, 3362, 0}}};
        result.actors.entries = {{1}, {2}};
        result.owner.playerId = owner;
        result.skilling.emplace().ownerId = owner;
        return result;
    }

    eld::protocol::GameplayTick completedTick(eld::protocol::GameplayTickDecoder& decoder,
                                              const eld::protocol::GameplayTick& input) {
        namespace wire = eld::protocol;
        wire::PacketDecoder packets;
        packets.append(wire::encodeGameplayTick(input));
        while (const auto packet = packets.next()) {
            auto tick = decoder.accept(*packet);
            if (packet->opcode == static_cast<std::uint8_t>(wire::ServerOpcode::TickComplete)) {
                REQUIRE(tick);
                CHECK_FALSE(packets.hasPendingBytes());
                return *tick;
            }
            CHECK_FALSE(tick);
        }
        FAIL("Missing TickComplete");
        return {};
    }
}

TEST_CASE("Stock skilling complete ticks separate owner XP and correlate replaced actions") {
    using namespace eld::client;
    namespace wire = eld::protocol;
    wire::GameplayTickDecoder aDecoder(true), bDecoder(true);
    SkillingRequests a, b;
    a.sent(11, MineIntent{{9, 0x1'0000'0001}});
    a.sent(12, LightLogIntent{2, 5, 4});
    auto tickA = skillingTick(20, 1);
    tickA.events = {wire::CommandReceipt{20, 11, wire::OutcomeCode::Accepted}};
    auto update = toGameplayUpdate(completedTick(aDecoder, tickA), eld::test::skillingProfile(), &a);
    CHECK(update.player.activeInteraction == 11);
    CHECK(update.outcomes == std::vector{GameplayOutcome::MiningAccepted});

    tickA = skillingTick(21, 1);
    tickA.events = {wire::CommandReceipt{21, 12, wire::OutcomeCode::Accepted},
                    wire::ActionOutcome{21, 11, wire::OutcomeCode::StaleTarget},
                    wire::ActionOutcome{21, 99, wire::OutcomeCode::InventoryFull}};
    tickA.skilling->miningExperience = 175;
    tickA.skilling->firemakingExperience = 400;
    const auto joinedTick = completedTick(aDecoder, tickA);
    update = toGameplayUpdate(joinedTick, eld::test::skillingProfile(), &a);
    CHECK(update.player.activeInteraction == 12);
    CHECK(update.outcomes == std::vector{GameplayOutcome::FiremakingAccepted, GameplayOutcome::StaleTarget});
    REQUIRE(update.player.skilling);
    CHECK(update.player.skilling->mining.xpTenths == 175);
    CHECK(update.player.skilling->firemaking.xpTenths == 400);
    CHECK(toGameplayUpdate(joinedTick, eld::test::skillingProfile(), &a).outcomes.empty());

    const auto partner = toGameplayUpdate(completedTick(bDecoder, skillingTick(21, 2)), eld::test::skillingProfile(), &b);
    REQUIRE(partner.player.skilling);
    CHECK(partner.player.skilling->mining.xpTenths == 0);
    CHECK(partner.player.skilling->firemaking.xpTenths == 0);
    CHECK(partner.outcomes.empty());
    auto wrongOwner = skillingTick(22, 2);
    wrongOwner.skilling->ownerId = 1;
    CHECK_FALSE(toGameplayUpdate(wrongOwner, eld::test::skillingProfile(), &b).player.skilling);

    tickA = skillingTick(22, 1);
    tickA.events = {wire::ActionOutcome{22, 12, wire::OutcomeCode::StaleInventory}};
    update = toGameplayUpdate(completedTick(aDecoder, tickA), eld::test::skillingProfile(), &a);
    CHECK_FALSE(update.player.activeInteraction);
    CHECK(update.outcomes == std::vector{GameplayOutcome::StaleInventory});
}

TEST_CASE("Legacy complete ticks project Oakwatch actions without skilling controls") {
    using namespace eld::client;
    namespace wire = eld::protocol;
    wire::GameplayTickDecoder decoder;
    auto tick = skillingTick(20, 1);
    tick.skilling.reset();
    tick.owner.woodcuttingExperience = 250;
    tick.owner.inventory[0] = wire::ItemStackState{4, 1};
    tick.owner.action = {wire::ActionKind::Chop, wire::ActionPhase::Working, 2};
    tick.events = {wire::CommandReceipt{20, 2, wire::OutcomeCode::Accepted}};
    const auto update = toGameplayUpdate(completedTick(decoder, tick), eld::test::oakwatchProfile());
    CHECK_FALSE(update.player.skilling);
    CHECK(update.copperRocks.empty());
    CHECK(update.player.activeInteraction == 2);
    CHECK(update.player.woodcuttingXpTenths == 250);
    REQUIRE(update.player.inventory[0]);
    CHECK(update.player.inventory[0]->cacheItemId == 1511);
    CHECK(update.outcomes == std::vector{GameplayOutcome::Accepted});
}
