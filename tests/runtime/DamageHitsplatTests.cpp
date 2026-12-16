#include "../support/CompatibilityProfiles.h"
#include <array>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "GameplayInterfaceAdapter.h"
#include "interface/DamageHitsplats.h"

using namespace eld::client;

TEST_CASE("Hitsplats use only positive applied damage and preserve zero-hit and miss chat", "[hitsplats]") {
    namespace wire = eld::protocol;
    wire::GameplayTick tick{};
    tick.owner.tick = 10;
    auto& combat = tick.combat.emplace();
    combat.owner.playerId = 1;
    combat.npcs.push_back({{1, 4}, 1});
    const wire::CombatActorRef local{wire::CombatActorKind::Player, 1, 2};
    const wire::CombatActorRef goblin{wire::CombatActorKind::Npc, 1, 4};
    tick.combatEvents = {
        wire::MeleeSwing{10, 1, local, goblin, 5, false, 0, 5},
        wire::MeleeSwing{10, 2, goblin, local, 0, true, 0, 9},
        wire::MeleeSwing{10, 3, local, goblin, 5, true, 3, 2},
        wire::MeleeSwing{10, 4, goblin, local, 0, true, 1, 8},
    };

    const auto update = toGameplayUpdate(tick, eld::test::meleeProfile());
    REQUIRE(update.combatFeedback.size() == 4);
    CHECK(update.combatFeedback[0].kind == CombatFeedback::Kind::Miss);
    CHECK(update.combatFeedback[1].kind == CombatFeedback::Kind::Damaged);
    CHECK(update.combatFeedback[1].damage == 0);
    REQUIRE(update.damage.size() == 2);
    CHECK(update.damage[0].serial == 3);
    CHECK(update.damage[0].target == DamageTarget{DamageTarget::Kind::Npc, 1, 4});
    CHECK(update.damage[0].appliedDamage == 3);
    CHECK(update.damage[1].target == DamageTarget{DamageTarget::Kind::Player, 1, 2});
    CHECK(update.damage[1].appliedDamage == 1);
    CHECK(toGameplayUpdate(tick, eld::test::oakwatchProfile()).damage.empty());
}

TEST_CASE("Hitsplats deduplicate, expire and resolve only the captured life", "[hitsplats]") {
    using namespace std::chrono_literals;
    constexpr auto start = DamageHitsplats::Clock::time_point{};
    const DamageTarget original{DamageTarget::Kind::Npc, 7, 4};
    const DamageTarget respawned{DamageTarget::Kind::Npc, 7, 5};
    const DamageTarget player{DamageTarget::Kind::Player, 7, 4};
    const std::array events{ConfirmedDamage{9, original, 3}, ConfirmedDamage{10, player, 2}};
    DamageHitsplats splats;
    splats.add(events, start);
    splats.add(events, start + 400ms);

    const auto scale = GENERATE(1, 2);
    CanvasTransform transform;
    const ClassicLayout layout;
    const int width = scale == 1 ? 765 : 1670;
    const int height = scale == 1 ? 503 : 1077;
    transform.resize(width, height, width, height);
    const auto viewport = transform.drawable(layout.world);
    std::optional liveNpc{original};
    auto find = [&](DamageTarget target) -> std::optional<InterfacePoint> {
        if (target == liveNpc || target == player) {
            return InterfacePoint{viewport.x + viewport.width / 2.0f, viewport.y + viewport.height / 2.0f};
        }
        return std::nullopt;
    };
    const auto numbers = splats.present(start, transform, layout.world, find);
    REQUIRE(numbers.size() == 2);
    CHECK(numbers[0].damage == 3);
    CHECK(numbers[0].point.x == Catch::Approx(260));
    CHECK(numbers[0].point.y == Catch::Approx(171));

    liveNpc.reset();
    const auto despawned = splats.present(start + 80ms, transform, layout.world, find);
    REQUIRE(despawned.size() == 1);
    CHECK(despawned[0].damage == 2);

    liveNpc = respawned;
    CHECK(splats.present(start + 100ms, transform, layout.world, find).size() == 1);
    const std::array fresh{ConfirmedDamage{11, respawned, 5}};
    splats.add(fresh, start + 120ms);
    const auto newLife = splats.present(start + 120ms, transform, layout.world, find);
    REQUIRE(newLife.size() == 2);
    CHECK(newLife[1].damage == 5);
    CHECK(splats.present(start + 900ms, transform, layout.world, find).size() == 1);
    CHECK(splats.present(start + 1s, transform, layout.world, find).empty());
}

TEST_CASE("Hitsplats omit a missing anchor and one outside the world viewport", "[hitsplats]") {
    constexpr auto now = DamageHitsplats::Clock::time_point{};
    DamageHitsplats splats;
    const std::array hits{ConfirmedDamage{1, {DamageTarget::Kind::Npc, 3, 2}, 7}};
    splats.add(hits, now);

    CanvasTransform transform;
    transform.resize(1670, 1077, 1670, 1077);
    const ClassicLayout layout;
    CHECK(splats.present(now, transform, layout.world,
                         [](DamageTarget) -> std::optional<InterfacePoint> { return std::nullopt; }).empty());
    CHECK(splats.present(now, transform, layout.world,
                         [](DamageTarget) { return InterfacePoint{2, 2}; }).empty());
}
