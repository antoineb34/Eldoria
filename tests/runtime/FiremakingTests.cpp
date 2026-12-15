#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "GameplayFixture.h"
#include "../../src/apps/StarterFiremaking.h"
#include "../../src/apps/elserver/app/LiveGameplayTiming.h"

using namespace eld::game;
using namespace eld::game::test;
namespace starter = eld::app::starter;

TEST_CASE("Combined Firemaking permits clear ground at both starter areas", "[firemaking]")
{
    using eld::world::TilePosition;
    constexpr TilePosition Oakwatch{8, 8, 0};
    constexpr TilePosition Copper{72, 8, 0};
    constexpr TilePosition Blocked{8, 9, 0};
    GameplayContent content;
    starter::addFiremaking(content, {});
    content.startingItems.push_back({starter::OrdinaryLogs, 1});
    auto spatial = spatialWorld(content);
    spatial.regionAt(Blocked)->collision.blockTile(Blocked);
    auto& settings = *content.firemaking;
    starter::addFiremakingArea(settings, spatial, Copper);
    starter::addFiremakingArea(settings, spatial, Oakwatch);
    const auto allows = [&](const TilePosition& tile) {
        return std::ranges::find(settings.allowedTiles, tile) != settings.allowedTiles.end();
    };
    CHECK_FALSE(allows(Blocked));
    CHECK_FALSE(allows({Oakwatch.x, Oakwatch.y, 1}));
    CHECK_FALSE(allows({40, 8, 0}));

    const auto site = GENERATE_COPY(Oakwatch, Copper);
    const bool liveRunning = GENERATE(false, true);
    if (liveRunning) {
        eld::elserver::useRunningTick(content);
    }
    const auto ignitionTicks = settings.ignitionTicks;
    const auto lifetimeTicks = settings.lifetimeTicks;
    const auto tickDuration = liveRunning ? eld::app::PlayerRunStep : eld::app::ClassicGameplayTick;
    CHECK(ignitionTicks * tickDuration == std::chrono::milliseconds(2400));
    CHECK(lifetimeTicks * tickDuration == std::chrono::seconds(60));
    REQUIRE(allows(site));
    GameWorld world(std::move(spatial), {site}, 1, std::move(content));
    const auto actor = world.join().value();
    const auto& player = world.players().at(actor);
    const auto accepted = world.advanceTick({{actor, LightLogCommand{1, 0, 1, player.inventory.revision()}}});
    REQUIRE(reported(accepted, actor, 1, OutcomePhase::Receipt, OutcomeCode::Accepted));
    for (std::uint32_t tick = 1; tick < ignitionTicks; ++tick) {
        world.advanceTick();
        CHECK(world.activeFires().empty());
    }
    world.advanceTick();
    REQUIRE(world.activeFires().size() == 1);
    CHECK(world.activeFires().begin()->second.tile == site);
    CHECK(player.position == TilePosition{site.x - 1, site.y, site.plane});
    CHECK(player.skills.experience(Skill::Firemaking) == 400);
    CHECK(quantity(player.inventory, starter::OrdinaryLogs) == 0);
}

TEST_CASE("Firemaking completes before an optional clipped west step", "[firemaking]")
{
    constexpr eld::world::TilePosition Site{9, 10, 0};
    constexpr eld::world::TilePosition West{8, 10, 0};
    constexpr eld::world::TilePosition North{9, 11, 0};
    using eld::world::FacingDirection;

    GameplayContent content;
    starter::addFiremaking(content, {Site});
    content.startingItems.push_back({starter::OrdinaryLogs, 2});
    auto spatial = spatialWorld(content);
    auto& collision = spatial.regionAt(Site)->collision;
    bool canStepWest = true;
    SECTION("open west step") {}
    SECTION("blocked west destination") {
        collision.blockTile(West);
        canStepWest = false;
    }
    SECTION("blocked west edge") {
        collision.blockEdge(Site, -1, 0);
        canStepWest = false;
    }

    GameWorld world(std::move(spatial), {Site, North}, 2, content);
    const auto actor = *world.join();
    const auto observer = *world.join();
    const auto& lighter = world.players().at(actor);
    const auto& other = world.players().at(observer);
    const auto bag = lighter.inventory.slots();
    const auto revision = lighter.inventory.revision();
    const auto otherBag = other.inventory.slots();
    const auto otherRevision = other.inventory.revision();
    const auto facing = lighter.facing;
    REQUIRE(revision > 0);

    const auto accepted = world.advanceTick({{actor, LightLogCommand{1, 0, 1, revision}}});
    REQUIRE(reported(accepted, actor, 1, OutcomePhase::Receipt, OutcomeCode::Accepted));
    const auto rejectedDueTick = world.tick() + 4;
    while (world.tick() + 1 < rejectedDueTick) {
        world.advanceTick();
    }
    CHECK(lighter.position == Site);
    CHECK(world.activeFires().empty());
    const auto replacement = world.advanceTick({
        {actor, LightLogCommand{2, 0, 2, revision - 1}},
        {observer, WalkCommand{1, North, {Site}}},
    });
    CHECK(replacement == std::vector<CommandOutcome>{
        {actor, 1, OutcomePhase::Terminal, OutcomeCode::Replaced},
        {actor, 2, OutcomePhase::Receipt, OutcomeCode::StaleInventory},
        {observer, 1, OutcomePhase::Receipt, OutcomeCode::Accepted},
    });
    CHECK(lighter.position == Site);
    CHECK(lighter.facing == facing);
    CHECK_FALSE(lighter.interaction);
    CHECK(lighter.inventory.slots() == bag);
    CHECK(lighter.inventory.revision() == revision);
    CHECK(lighter.skills.experience(Skill::Firemaking) == 0);
    CHECK(world.activeFires().empty());
    REQUIRE(other.position == Site);

    const auto retries = world.advanceTick({
        {actor, LightLogCommand{3, 0, 1, revision}},
        {observer, LightLogCommand{2, 0, 1, otherRevision}},
    });
    REQUIRE(retries == std::vector<CommandOutcome>{
        {actor, 3, OutcomePhase::Receipt, OutcomeCode::Accepted},
        {observer, 2, OutcomePhase::Receipt, OutcomeCode::Accepted},
    });
    const auto ignitionTick = world.tick() + 4;
    while (world.tick() + 1 < ignitionTick) {
        world.advanceTick();
    }
    CHECK(lighter.position == Site);
    CHECK(lighter.inventory.slots() == bag);
    CHECK(lighter.skills.experience(Skill::Firemaking) == 0);
    CHECK(world.activeFires().empty());

    CHECK(world.advanceTick() == std::vector<CommandOutcome>{
        {actor, 3, OutcomePhase::Terminal, OutcomeCode::Completed},
        {observer, 2, OutcomePhase::Terminal, OutcomeCode::TargetUnavailable},
    });
    CHECK(world.tick() == ignitionTick);
    CHECK(lighter.position == (canStepWest ? West : Site));
    CHECK(lighter.facing == (canStepWest ? FacingDirection::West : facing));
    CHECK(lighter.lastWalkSequence == 0);
    CHECK(other.position == Site);
    CHECK_FALSE(lighter.interaction);
    CHECK_FALSE(other.interaction);
    CHECK(quantity(lighter.inventory, starter::OrdinaryLogs) == 1);
    CHECK(quantity(lighter.inventory, starter::Tinderbox) == 1);
    CHECK(lighter.inventory.revision() == revision + 1);
    CHECK(lighter.skills.experience(Skill::Firemaking) == 400);
    CHECK(other.inventory.slots() == otherBag);
    CHECK(other.inventory.revision() == otherRevision);
    CHECK(other.skills.experience(Skill::Firemaking) == 0);

    REQUIRE(world.activeFires().size() == 1);
    const auto fire = world.activeFires().begin()->second;
    CHECK(fire.tile == Site);
    CHECK(fire.startTick == ignitionTick);
    REQUIRE(fire.expiryTick == ignitionTick + 100);
    while (world.tick() + 1 < fire.expiryTick) {
        world.advanceTick();
    }
    CHECK(world.activeFires().contains(fire.id));
    CHECK(world.visibleGroundItems(actor).empty());
    CHECK(world.visibleGroundItems(observer).empty());
    world.advanceTick();
    CHECK(world.activeFires().empty());
    const auto actorPiles = world.visibleGroundItems(actor);
    const auto observerPiles = world.visibleGroundItems(observer);
    REQUIRE(actorPiles.size() == 1);
    REQUIRE(observerPiles.size() == 1);
    CHECK(actorPiles.front().id == observerPiles.front().id);
    CHECK(actorPiles.front().tile == observerPiles.front().tile);
    CHECK(actorPiles.front().stack == observerPiles.front().stack);
    CHECK(actorPiles.front().tile == Site);
    CHECK(actorPiles.front().stack == ItemStack{starter::Ashes, 1});
}
