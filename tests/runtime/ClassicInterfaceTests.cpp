#include <catch2/catch_test_macros.hpp>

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
            {"Walk here", WalkSelection{{3232, 3233, 0}, false}},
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
    CHECK_FALSE(isCurrent({27, 13, 2}, state));
    CHECK_FALSE(isCurrent({28, 13, 1}, state));
    CHECK_FALSE(isCurrent({27, 13, 0}, state));
    CHECK_FALSE(isCurrent(original, std::nullopt));
}
