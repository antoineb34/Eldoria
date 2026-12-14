#include <array>

#include <catch2/catch_test_macros.hpp>

#include "OnlineMovement.h"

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
    CHECK(movement.apply(WorldSnapshot{1}, start) == None);
    const auto command = movement.request(std::array{east, start, west});
    REQUIRE(command);
    movement.predict(4, {east, start, west});
    CHECK(movement.nextStep() == east);
    CHECK(movement.walkDestination() == west);
    CHECK_FALSE(movement.request(std::array{west}));
    CHECK(movement.apply(WorldSnapshot{2}, start) == None);
    CHECK(movement.awaitingReply());
    CHECK(movement.apply(WorldSnapshot{3, 4, WalkOutcome::Accepted, 1}, east) == None);
    CHECK_FALSE(movement.awaitingReply());
    CHECK(movement.nextStep() == start);
    CHECK(movement.walkDestination() == west);
    CHECK(movement.apply(WorldSnapshot{4, 4, WalkOutcome::Accepted, 2}, start) == None);
    CHECK(movement.nextStep() == west);
    CHECK(movement.apply(WorldSnapshot{5, 4, WalkOutcome::Accepted, 3}, west) == None);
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
        CHECK(movement.apply(WorldSnapshot{2, 1, WalkOutcome::Rejected, 0}, start) == Rejected);
        CHECK(movement.apply(WorldSnapshot{3, 1, WalkOutcome::Rejected, 0}, start) == None);
    }
    SECTION("Interruption cancels the remainder of an accepted route") {
        CHECK(movement.apply(WorldSnapshot{2, 1, WalkOutcome::Accepted, 1}, east) == None);
        CHECK(movement.nextStep() == further);
        CHECK(movement.apply(WorldSnapshot{3, 1, WalkOutcome::Interrupted, 1}, east) == Interrupted);
        CHECK(movement.apply(WorldSnapshot{4, 1, WalkOutcome::Interrupted, 1}, east) == None);
    }
    SECTION("A newer server interaction interrupts a manual destination") {
        CHECK(movement.apply(WorldSnapshot{2, 1, WalkOutcome::Accepted, 1}, east) == None);
        CHECK(movement.apply(WorldSnapshot{3, 1, WalkOutcome::Accepted, 1}, east, 2) == Interrupted);
    }
    SECTION("An authoritative step outside the route drops speculation") {
        CHECK(movement.apply(WorldSnapshot{2, 1, WalkOutcome::Accepted, 1}, west) == Diverged);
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
