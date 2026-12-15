#include <array>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "GameplayFixture.h"
#include "GameplayTick.h"
#include "OnlineMovement.h"
#include "PacketDecoder.h"
#include "PlayerController.h"
#include "app/GameplayGateway.h"
#include "interface/ContextMenu.h"

using eld::client::OnlineMovement;
using eld::protocol::WalkOutcome;
using eld::protocol::WorldSnapshot;
using eld::world::TilePosition;

TEST_CASE("Online movement reconciles repeated tiles by request sequence and step")
{
    OnlineMovement movement;
    using enum OnlineMovement::Correction;
    const TilePosition start{8, 8, 0};
    const TilePosition east{9, 8, 0};
    const TilePosition west{7, 8, 0};

    CHECK_FALSE(movement.request(std::array{east}));
    CHECK_FALSE(movement.walkDestination());
    CHECK(movement.apply(WorldSnapshot{1}, start).correction == None);
    const auto command = movement.request(std::array{east, start, west});
    REQUIRE(command);
    movement.predict(4, {east, start, west});
    CHECK(movement.nextStep() == east);
    CHECK(movement.walkDestination() == west);
    CHECK_FALSE(movement.request(std::array{west}));
    CHECK(movement.apply(WorldSnapshot{2}, start).correction == None);
    CHECK(movement.awaitingReply());
    CHECK(movement.apply(WorldSnapshot{3, 4, WalkOutcome::Accepted, 1}, east).correction == None);
    CHECK_FALSE(movement.awaitingReply());
    CHECK(movement.nextStep() == start);
    CHECK(movement.walkDestination() == west);
    CHECK(movement.apply(WorldSnapshot{4, 4, WalkOutcome::Accepted, 2}, start).correction == None);
    CHECK(movement.nextStep() == west);
    CHECK(movement.apply(WorldSnapshot{5, 4, WalkOutcome::Accepted, 3}, west).correction == None);
    CHECK_FALSE(movement.nextStep());
    CHECK_FALSE(movement.walkDestination());
}

TEST_CASE("Online movement stops prediction once when a route is rejected or interrupted")
{
    OnlineMovement movement;
    using enum OnlineMovement::Correction;
    const TilePosition start{8, 8, 0};
    const TilePosition east{9, 8, 0};
    const TilePosition further{10, 8, 0};
    const TilePosition west{7, 8, 0};
    movement.apply(WorldSnapshot{1}, start);
    REQUIRE(movement.request(std::array{east, further}));
    movement.predict(1, {east, further});
    CHECK(movement.walkDestination() == further);

    SECTION("Rejection on the same position still corrects speculation") {
        CHECK(movement.apply(WorldSnapshot{2, 1, WalkOutcome::Rejected, 0}, start).correction == Rejected);
        CHECK(movement.apply(WorldSnapshot{3, 1, WalkOutcome::Rejected, 0}, start).correction == None);
    }
    SECTION("Interruption cancels the remainder of an accepted route") {
        CHECK(movement.apply(WorldSnapshot{2, 1, WalkOutcome::Accepted, 1}, east).correction == None);
        CHECK(movement.nextStep() == further);
        CHECK(movement.apply(WorldSnapshot{3, 1, WalkOutcome::Interrupted, 1}, east).correction == Interrupted);
        CHECK(movement.apply(WorldSnapshot{4, 1, WalkOutcome::Interrupted, 1}, east).correction == None);
    }
    SECTION("A newer server interaction interrupts a manual destination") {
        CHECK(movement.apply(WorldSnapshot{2, 1, WalkOutcome::Accepted, 1}, east).correction == None);
        CHECK(movement.apply(WorldSnapshot{3, 1, WalkOutcome::Accepted, 1}, east, 2).correction == Interrupted);
    }
    SECTION("An authoritative step outside the route drops speculation") {
        CHECK(movement.apply(WorldSnapshot{2, 1, WalkOutcome::Accepted, 1}, west).correction == Diverged);
        CHECK(movement.position() == west);
    }

    CHECK_FALSE(movement.nextStep());
    CHECK_FALSE(movement.awaitingReply());
    CHECK_FALSE(movement.walkDestination());
}

TEST_CASE("A correlated walk failure clears prediction without a walk snapshot receipt")
{
    OnlineMovement movement;
    const TilePosition start{8, 8, 0};
    const TilePosition east{9, 8, 0};
    movement.apply(WorldSnapshot{1}, start);
    movement.predict(4, {east});

    CHECK_FALSE(movement.rejectPending(3));
    CHECK(movement.walkDestination() == east);
    CHECK(movement.rejectPending(4));
    CHECK_FALSE(movement.awaitingReply());
    CHECK_FALSE(movement.walkDestination());
    CHECK(movement.position() == start);
    CHECK(movement.request(std::array{east}));
}

TEST_CASE("Rapid world and minimap walk replacement waits for a settled authoritative step",
          "[online-walk-replay]")
{
    using namespace eld::protocol;
    using eld::client::WalkSelection;
    using eld::client::WalkSource;
    using enum OnlineMovement::Correction;
    namespace game = eld::game;
    namespace world = eld::world;

    const auto clickSource = GENERATE(WalkSource::Viewport, WalkSource::Minimap);
    enum class Replay { Original, Replacement, LocallyBlocked, ServerRejected };
    const auto replay = GENERATE(Replay::Original, Replay::Replacement, Replay::LocallyBlocked,
                                 Replay::ServerRejected);
    CAPTURE(static_cast<int>(clickSource), static_cast<int>(replay));

    const TilePosition start{8, 8, 0};
    const TilePosition east{9, 8, 0};
    const TilePosition oldGoal{10, 8, 0};
    const TilePosition newGoal{9, 9, 0};
    const auto spatial = [&](bool blocked) {
        auto map = game::test::spatialWorld({});
        if (blocked) {
            map.regionAt(newGoal)->collision.blockTile(newGoal);
        }
        return map;
    };

    game::GameWorld server(spatial(replay == Replay::ServerRejected), {start}, 1);
    const auto id = server.join().value();
    eld::elserver::GameplayIngress ingress;
    GameplayTickDecoder decoder;
    const auto step = [&] {
        const auto events = eld::elserver::advanceGameplayTick(server, ingress.take());
        const auto view = eld::elserver::makeGameplayView(server, id, events);
        PacketDecoder packets;
        packets.append(encodeGameplayTick(view));
        while (const auto packet = packets.next()) {
            if (auto complete = decoder.accept(*packet)) {
                REQUIRE_FALSE(packets.hasPendingBytes());
                return *complete;
            }
        }
        FAIL("Server must publish a complete tick");
        return GameplayTick{};
    };

    const auto send = [&](WalkRequest request, std::uint32_t sequence) {
        request.sequence = sequence;
        CHECK(ingress.enqueue(id, GameplayRequest{std::move(request)}) ==
              eld::elserver::GameplayIngress::Result::Enqueued);
    };
    const auto authoritative = [](const auto& tick) {
        const auto tile = tick.world.players.front().tile;
        return TilePosition{tile.x, tile.y, tile.plane};
    };

    const auto localMap = spatial(replay == Replay::LocallyBlocked);
    const world::Pathfinder pathfinder;
    eld::client::Player player{start};
    eld::client::PlayerController controller(player, localMap, pathfinder);
    OnlineMovement movement;
    const auto initial = step();
    REQUIRE(initial.world.tick == 1);
    CHECK(movement.apply(initial.world, authoritative(initial)).correction == None);
    REQUIRE(controller.correctTo(authoritative(initial)));

    auto first = movement.request(std::array{east, oldGoal});
    REQUIRE(first);
    send(*first, 1);
    movement.predict(1, {east, oldGoal});
    REQUIRE(movement.startStep(controller, player.tile, true));
    CHECK(controller.update(0.2f).positionChanged);
    CHECK(player.tile == start);

    const WalkSelection interim{oldGoal, false, clickSource};
    movement.queueWalk({interim.destination});
    CHECK_FALSE(movement.takeReadyWalk(player.tile, controller.moving()));

    const auto accepted = step();
    REQUIRE(accepted.world.tick == 2);
    CHECK(accepted.world.lastWalkSequence == 1);
    CHECK(accepted.world.stepsTaken == 1);
    CHECK(accepted.world.walkOutcome == WalkOutcome::Accepted);
    CHECK(authoritative(accepted) == east);
    CHECK(movement.apply(accepted.world, authoritative(accepted)).correction == None);
    CHECK_FALSE(movement.awaitingReply());
    CHECK(controller.moving());
    CHECK(controller.destinationTile() == east);

    const WalkSelection replacement{newGoal, false, clickSource};
    movement.queueWalk({replacement.destination});
    if (replay == Replay::Original) {
        // The original dispatch checked only awaitingReply. It would send now.
        const auto premature = movement.request(std::array{replacement.destination});
        REQUIRE(premature);
        send(*premature, 2);
        movement.predict(2, {replacement.destination});
        const auto early = step();
        CHECK(early.world.tick == 3);
        CHECK(early.world.walkOutcome == WalkOutcome::Accepted);
        CHECK(authoritative(early) == newGoal);
        CHECK(movement.apply(early.world, authoritative(early)).correction == None);
        // The old renderer would have treated this newer tile as a position correction.
        CHECK(player.tile == start);
        CHECK(controller.moving());
        CHECK(controller.destinationTile() != authoritative(early));
        return;
    }

    CHECK_FALSE(movement.takeReadyWalk(player.tile, controller.moving()));
    CHECK_FALSE(movement.takeReadyWalk(east, true));
    CHECK_FALSE(movement.takeReadyWalk(start, false));
    CHECK(ingress.take().empty());
    REQUIRE(controller.update(0.5f).stepCompleted);
    CHECK(player.tile == east);
    const auto ready = movement.takeReadyWalk(player.tile, controller.moving());
    REQUIRE(ready);
    CHECK(ready->destination == newGoal);
    CHECK_FALSE(movement.takeReadyWalk(player.tile, controller.moving()));
    const auto route = pathfinder.findPath(localMap, player.tile, ready->destination);

    if (replay == Replay::LocallyBlocked) {
        CHECK_FALSE(localMap.canMove(east, newGoal));
        CHECK(route.status != world::PathStatus::Success);
        CHECK(ingress.take().empty());
        CHECK(movement.nextStep() == oldGoal);
        const auto continued = step();
        CHECK(continued.world.tick == 3);
        CHECK(continued.world.lastWalkSequence == 1);
        CHECK(continued.world.walkOutcome == WalkOutcome::Accepted);
        CHECK(authoritative(continued) == oldGoal);
        return;
    }

    REQUIRE(route.status == world::PathStatus::Success);
    auto outgoing = movement.request(route.tiles);
    REQUIRE(outgoing);
    CHECK(outgoing->source == Tile{9, 8, 0});
    send(*outgoing, 2);
    movement.predict(2, route.tiles);
    REQUIRE(movement.startStep(controller, player.tile, true));
    const auto replaced = step();
    CHECK(replaced.world.tick == 3);
    CHECK(replaced.world.lastWalkSequence == 2);
    if (replay == Replay::ServerRejected) {
        CHECK(replaced.world.walkOutcome == WalkOutcome::Rejected);
        CHECK(replaced.world.stepsTaken == 0);
        CHECK(authoritative(replaced) == east);
        CHECK(replaced.events == std::vector<GameplayEvent>{CommandReceipt{3, 2, OutcomeCode::InvalidWalk}});
        const auto result = movement.apply(replaced.world, authoritative(replaced));
        CHECK(result.correction == Rejected);
        CHECK(result.resetPosition);
        REQUIRE(controller.correctTo(authoritative(replaced)));
        CHECK(player.tile == east);
        CHECK_FALSE(controller.moving());
        CHECK_FALSE(movement.nextStep());
    } else {
        CHECK(replaced.world.walkOutcome == WalkOutcome::Accepted);
        CHECK(replaced.world.stepsTaken == 1);
        CHECK(authoritative(replaced) == newGoal);
        CHECK(controller.destinationTile() == newGoal);
        CHECK(movement.apply(replaced.world, authoritative(replaced)).correction == None);
    }
}

TEST_CASE("Batched walk confirmations preserve every step for the mover and observer")
{
    using namespace eld::protocol;
    using eld::client::RemoteMovement;
    using eld::world::FacingDirection;
    using enum OnlineMovement::Correction;

    constexpr float Interval = 0.6f;
    const TilePosition start{8, 8, 0};
    const TilePosition east{9, 8, 0};
    const TilePosition north{9, 9, 0};
    const std::vector<TilePosition> route{east, north, {8, 9, 0}, start, east,
        {10, 8, 0}, {11, 8, 0}, {12, 8, 0}, {13, 8, 0}, {14, 8, 0}, {15, 8, 0}, {16, 8, 0}};

    eld::game::GameWorld server(eld::game::test::spatialWorld({}), {start, {8, 7, 0}}, 2);
    const auto mover = server.join().value();
    const auto observer = server.join().value();
    eld::elserver::GameplayIngress ingress;
    const auto map = eld::game::test::spatialWorld({});
    const eld::world::Pathfinder pathfinder;
    eld::client::Player player{start};
    eld::client::PlayerController controller(player, map, pathfinder);
    OnlineMovement movement;
    RemoteMovement remote;
    REQUIRE(controller.correctTo(start));
    remote.reset(start);

    const auto publish = [&](TilePosition expected, std::uint16_t steps) {
        const auto events = eld::elserver::advanceGameplayTick(server, ingress.take());
        const auto owner = eld::elserver::makeGameplayView(server, mover, events);
        const auto peer = eld::elserver::makeGameplayView(server, observer, events);
        REQUIRE(owner.world.stepsTaken == steps);
        const auto tile = owner.world.players.front().tile;
        CHECK(peer.world.players.front().tile == tile);
        const TilePosition position{tile.x, tile.y, tile.plane};
        REQUIRE(position == expected);
        const auto result = movement.apply(owner.world, position);
        CHECK(result.correction == None);
        CHECK_FALSE(result.resetPosition);
        remote.confirm(position);
    };

    publish(start, 0);
    auto request = movement.request(route);
    REQUIRE(request);
    request->sequence = 1;
    REQUIRE(ingress.enqueue(mover, GameplayRequest{*request}) == eld::elserver::GameplayIngress::Result::Enqueued);
    movement.predict(1, route);
    REQUIRE(movement.startStep(controller, player.tile, true));
    CHECK(controller.update(0.15f, Interval).positionChanged);

    publish(east, 1);
    remote.advance(0.15f, Interval);
    const auto before = remote.pose(Interval, FacingDirection::South);
    for (std::size_t i = 1; i < 5; ++i) {
        publish(route[i], static_cast<std::uint16_t>(i + 1));
    }
    CHECK(controller.destinationTile() == east);
    CHECK(player.tile == start);
    CHECK(remote.pose(Interval, FacingDirection::South).tile == before.tile);
    CHECK(remote.pose(Interval, FacingDirection::South).local == before.local);

    const auto first = controller.update(0.55f, Interval);
    REQUIRE(first.stepCompleted);
    CHECK(first.remainingTime == Catch::Approx(0.1f));
    CHECK(player.tile == east);
    REQUIRE(movement.startStep(controller, player.tile, false));
    CHECK(controller.destinationTile() == north);
    CHECK(controller.update(first.remainingTime, Interval).positionChanged);
    remote.advance(0.55f, Interval);
    const auto atTurn = remote.pose(Interval, FacingDirection::South);
    CHECK(atTurn.tile == player.tile);
    CHECK(atTurn.local.x == Catch::Approx(player.local.x));
    CHECK(atTurn.local.y == Catch::Approx(player.local.y));
    CHECK(atTurn.facing == FacingDirection::North);

    for (std::size_t i = 1; i < route.size(); ++i) {
        if (i >= 5) {
            publish(route[i], static_cast<std::uint16_t>(i + 1));
            REQUIRE(movement.startStep(controller, player.tile, false));
        }
        REQUIRE(controller.update(Interval, Interval).stepCompleted);
        remote.advance(Interval, Interval);
        CHECK(player.tile == route[i]);
        CHECK(remote.pose(Interval, FacingDirection::South).tile == route[i]);
        if (i < 4) {
            REQUIRE(movement.startStep(controller, player.tile, false));
        }
    }
    CHECK_FALSE(remote.moving());
}

TEST_CASE("A queued destination can replace a route while its confirmed steps are playing")
{
    using namespace eld::protocol;
    using enum OnlineMovement::Correction;

    const TilePosition start{8, 8, 0};
    const TilePosition east{9, 8, 0};
    const TilePosition further{10, 8, 0};
    const TilePosition oldGoal{11, 8, 0};
    const TilePosition newGoal{10, 9, 0};
    const auto map = eld::game::test::spatialWorld({});
    const eld::world::Pathfinder pathfinder;
    eld::client::Player player{start};
    eld::client::PlayerController controller(player, map, pathfinder);
    REQUIRE(controller.correctTo(start));
    OnlineMovement movement;
    movement.apply(WorldSnapshot{1}, start);
    movement.predict(1, {east, further, oldGoal});
    REQUIRE(movement.startStep(controller, player.tile, true));
    movement.queueWalk({oldGoal});
    movement.queueWalk({newGoal});
    CHECK_FALSE(movement.takeReadyWalk(player.tile, controller.moving()));

    CHECK(movement.apply(WorldSnapshot{2, 1, WalkOutcome::Accepted, 1}, east).correction == None);
    CHECK(movement.apply(WorldSnapshot{3, 1, WalkOutcome::Accepted, 2}, further).correction == None);
    const auto replacement = movement.takeReadyWalk(player.tile, controller.moving());
    REQUIRE(replacement);
    CHECK(replacement->destination == newGoal);
    const auto request = movement.request(std::array{newGoal});
    REQUIRE(request);
    CHECK(request->source == Tile{10, 8, 0});
    movement.predict(2, {newGoal});
    CHECK_FALSE(movement.startStep(controller, player.tile, true));
    CHECK(controller.destinationTile() == east);

    const bool accepted = GENERATE(false, true);
    const auto snapshot = accepted ? WorldSnapshot{4, 2, WalkOutcome::Accepted, 1}
                                   : WorldSnapshot{4, 2, WalkOutcome::Rejected, 0};
    const auto result = movement.apply(snapshot, accepted ? newGoal : further);
    CHECK(result.correction == (accepted ? None : Rejected));
    CHECK_FALSE(result.resetPosition);
    REQUIRE(controller.update(0.6f).stepCompleted);
    CHECK(player.tile == east);
    REQUIRE(movement.startStep(controller, player.tile, true));
    REQUIRE(controller.update(0.6f).stepCompleted);
    CHECK(player.tile == further);
    CHECK(movement.startStep(controller, player.tile, true) == accepted);
    if (accepted) {
        REQUIRE(controller.update(0.6f).stepCompleted);
        CHECK(player.tile == newGoal);
    }
}
