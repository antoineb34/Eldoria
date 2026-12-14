#include <catch2/catch_test_macros.hpp>

#include "interface/ClassicLayout.h"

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
    CHECK(world.x > layout.world.x);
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
