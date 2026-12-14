#include <catch2/catch_test_macros.hpp>

#include "session/GameplayIngress.h"

using eld::elserver::DuplicateCommand;
using eld::elserver::GameplayIngress;
using namespace eld::protocol;

TEST_CASE("Gameplay ingress keeps mixed commands in server receive order")
{
    GameplayIngress ingress;
    using enum GameplayIngress::Result;

    CHECK(ingress.enqueue(20, ChopRequest{1, {4, 17}}) == Enqueued);
    CHECK(ingress.enqueue(10, WalkRequest{1, {3232, 3232, 0}, {{1, 0}}}) == Enqueued);
    CHECK(ingress.enqueue(20, TakeRequest{2, 8}) == Enqueued);
    CHECK(ingress.enqueue(10, DropRequest{2, 5, 12, 1}) == Enqueued);
    CHECK(ingress.enqueue(20, CancelActionRequest{3, 1}) == Enqueued);

    const auto commands = ingress.take();
    REQUIRE(commands.size() == 5);
    CHECK(commands[0].playerId == 20);
    CHECK(commands[1].playerId == 10);
    CHECK(commands[2].playerId == 20);
    CHECK(commands[3].playerId == 10);
    CHECK(commands[4].playerId == 20);
    CHECK(std::get<ChopRequest>(std::get<GameplayRequest>(commands[0].value)).target.revision == 17);
    CHECK(std::get<DropRequest>(std::get<GameplayRequest>(commands[3].value)).inventoryRevision == 12);
    CHECK(ingress.take().empty());
}

TEST_CASE("Duplicate and gap sequences cannot execute another gameplay command")
{
    GameplayIngress ingress;
    using enum GameplayIngress::Result;

    CHECK(ingress.enqueue(1, TakeRequest{1, 8}) == Enqueued);
    CHECK(ingress.enqueue(1, TakeRequest{1, 8}) == Enqueued);
    CHECK(ingress.enqueue(1, DropRequest{3, 0, 1, 1}) == InvalidSequence);
    CHECK(ingress.enqueue(1, DropRequest{2, 0, 1, 1}) == Enqueued);
    const auto commands = ingress.take();
    REQUIRE(commands.size() == 3);
    CHECK(std::get<DuplicateCommand>(commands[1].value).sequence == 1);
    CHECK(commandSequence(std::get<GameplayRequest>(commands[2].value)) == 2);

    CHECK(ingress.enqueue(1, TakeRequest{1, 8}) == Enqueued);
    CHECK(std::get<DuplicateCommand>(ingress.take()[0].value).sequence == 1);
}

TEST_CASE("Gameplay ingress bounds memory and discards a disconnected player's requests")
{
    GameplayIngress ingress;
    using enum GameplayIngress::Result;

    CHECK(ingress.enqueue(2, TakeRequest{1, 8}) == Enqueued);
    for (std::uint32_t sequence = 1; sequence <= GameplayIngress::MaxPendingPerPlayer; ++sequence) {
        CHECK(ingress.enqueue(1, ChopRequest{sequence, {4, 17}}) == Enqueued);
    }
    CHECK(ingress.enqueue(1, ChopRequest{9, {4, 17}}) == Full);
    CHECK(ingress.enqueue(1, ChopRequest{1, {4, 17}}) == Full);

    ingress.discard(1);
    const auto commands = ingress.take();
    REQUIRE(commands.size() == 1);
    CHECK(commands[0].playerId == 2);

    CHECK(ingress.enqueue(3, TakeRequest{1, 8}) == Enqueued);
    CHECK(ingress.enqueue(2, TakeRequest{2, 8}) == Enqueued);
    CHECK(ingress.take().size() == 2);

    for (std::uint32_t player = 4; player < 4 + GameplayIngress::MaxPendingCommands; ++player) {
        CHECK(ingress.enqueue(player, TakeRequest{1, 8}) == Enqueued);
    }
    CHECK(ingress.enqueue(300, TakeRequest{1, 8}) == Full);
    CHECK(ingress.take().size() == GameplayIngress::MaxPendingCommands);
}
