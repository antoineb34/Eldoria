#include <catch2/catch_test_macros.hpp>

#include "command/CommandReader.h"
#include "command/CommandWriter.h"
#include "explorer/WorldProceduralTools.h"

namespace {
using namespace eld;
using namespace eld::forge;
using eld::elforge::WorldProceduralForm;

constexpr WorldArea Area{127, 191, 4, 4, 2};

std::vector<Command> roundTrip(std::vector<Command> commands) {
    const CommandSequence input{WorldTarget{{258, 259, 514, 515}}, std::move(commands)};
    const auto recipe = CommandWriter{}.write(input);
    auto replay = CommandReader{}.read(recipe);
    REQUIRE(CommandWriter{}.write(replay) == recipe);
    return replay.commands;
}

template<class T>
const T& worldEdit(const Command& command) {
    return std::get<T>(std::get<WorldCommand>(command));
}
}

TEST_CASE("World profile and corridor resolve source samples across region seams", "[unit][world-tools]") {
    WorldProceduralForm form;
    form.setBase = true;
    form.baseTicks = 44;
    form.noise = true;
    form.variation = {4294967295u, 8, 4, 3};
    form.deltaTicks = -7;
    form.path = {{0, 0, 32}, {1, 2, 35}, {3, 3, 38}};
    form.grade.overlay = 0;
    form.grade.solid = false;
    const auto commands = roundTrip({WorldCommand{form.profile(Area)}, WorldCommand{form.corridor(Area)}});
    const auto& profile = worldEdit<TerrainProfile>(commands[0]);
    REQUIRE(profile.area.plane == Area.plane);
    REQUIRE(profile.features.front().center.x == 128.5);
    REQUIRE(profile.features.front().center.y == 192.5);
    REQUIRE(profile.features.front().deltaTicks == -7);
    REQUIRE(profile.noise->seed == 4294967295u);
    const auto sample = [](auto) { return 80; };
    const auto stroke = profileStroke(profile, sample);
    REQUIRE(stroke.heights.size() == 16);
    REQUIRE(stroke.sourcePlane == 2);

    const auto& corridor = worldEdit<GradeCorridor>(commands[1]);
    REQUIRE(corridor.line[1].center.x == 128);
    REQUIRE(corridor.line[1].center.y == 193);
    REQUIRE(corridor.line[1].heightTicks == 35);
    REQUIRE(corridor.overlay == 0);
    REQUIRE(corridor.solid.has_value());
    REQUIRE_FALSE(*corridor.solid);
    const auto moved = form.corridor({0, 0, 4, 4, 0});
    REQUIRE(moved.line[1].center.x == 1);
    REQUIRE(moved.line[1].center.y == 2);
    REQUIRE(moved.area.plane == 0);
    REQUIRE_THROWS(form.corridor({0, 0, 1, 1, 0}));
    form.path[1] = form.path.front();
    REQUIRE_THROWS(form.corridor(Area));
    REQUIRE_THROWS(form.profile({16383, 0, 2, 1, 0}));
}

TEST_CASE("World scatter retains constraints without reusing a disabled path", "[unit][world-tools]") {
    WorldProceduralForm form;
    REQUIRE_THROWS(form.scatter(Area));
    form.nearPath = true;
    auto& scatter = form.scatterOptions;
    scatter.definitions = {1278, 1280};
    scatter.seed = 53;
    scatter.count = 2;
    scatter.spacing = 3;
    scatter.constraints->minimum = 1;
    scatter.constraints->minHeightTicks = 22;
    scatter.constraints->maxHeightTicks = 44;
    scatter.constraints->maxSlopeTicks = 4;
    scatter.constraints->rotations = {0, 1, 2, 3};
    scatter.constraints->maxDistance = 2;
    REQUIRE_THROWS(form.scatter(Area));
    form.path = {{0, 0, 0}, {3, 0, 0}};
    const auto commands = roundTrip({WorldCommand{form.scatter(Area)}});
    const auto& result = worldEdit<ScatterLocations>(commands.front());
    REQUIRE(result.definitions == scatter.definitions);
    REQUIRE(result.area.plane == 2);
    REQUIRE(result.seed == 53);
    REQUIRE(result.constraints->minHeightTicks == 22);
    REQUIRE(result.constraints->maxHeightTicks == 44);
    REQUIRE(result.constraints->maxSlopeTicks == 4);
    REQUIRE(result.constraints->minimum == 1);
    REQUIRE(result.constraints->line.back().x == 130);
    form.nearPath = false;
    REQUIRE(form.scatter(Area).constraints->line.empty());
}

TEST_CASE("Captured assembly parts are relative to the first placement and preserve native shape", "[unit][world-tools]") {
    WorldProceduralForm form;
    REQUIRE_THROWS(form.assembly(Area));
    std::array selected{
        Placement{PlacementId{1}, 258, {54, 1, {63, 62}, 10, 2}},
        Placement{PlacementId{2}, 515, {55, 2, {0, 0}, 11, 3}}
    };
    form.capture(selected);
    form.turns = 3;
    form.assemblyOptions.name = "Pair";
    selected[1].region = 4096;
    REQUIRE_THROWS(form.capture(selected));
    auto anchor = form.assembly(Area);
    form.alongPath = true;
    form.assemblyOptions.spacing = 2.5;
    form.assemblyOptions.followPath = true;
    form.path = {{0, 0, 0}, {1, 3, 0}};
    const auto commands = roundTrip({WorldCommand{anchor}, WorldCommand{form.assembly(Area)}});
    const auto& placed = worldEdit<PlaceAssembly>(commands[0]);
    REQUIRE(placed.parts.size() == 2);
    REQUIRE(placed.parts[1].offset == std::array{1, 2, 1});
    REQUIRE(placed.parts[1].shape == 11);
    REQUIRE(placed.parts[1].rotation == 3);
    REQUIRE(placed.name == "Pair");
    REQUIRE(placed.rotateFootprints);
    REQUIRE(placed.anchors.front().position == std::array{127, 191, 2});
    REQUIRE(placed.anchors.front().turns == 3);
    REQUIRE(placed.line.empty());
    const auto& repeated = worldEdit<PlaceAssembly>(commands[1]);
    REQUIRE(repeated.anchors.empty());
    REQUIRE(repeated.line.back().x == 128);
    REQUIRE(repeated.line.back().y == 194);
    REQUIRE(repeated.plane == 2);
    REQUIRE(repeated.spacing == 2.5);
    REQUIRE(repeated.followPath);
}

TEST_CASE("World PNGs become replayable north-up samples and a single mask paint batch", "[unit][world-tools]") {
    WorldProceduralForm form;
    form.zeroTicks = 20;
    form.floor = 12;
    const WorldArea area{127, 191, 2, 2, 1};
    const graphics::RgbaImage image{2, 2, {{3,3,3,255}, {}, {128,128,128,255}, {40,40,40,255}}};
    const auto commands = roundTrip(form.raster(area, image, false));
    const auto& stamp = worldEdit<StampHeightmap>(commands.front());
    REQUIRE(stamp.samples == "03..8028");
    const auto stroke = heightmapStroke(stamp);
    REQUIRE(stroke.heights[0].position.y == 192);
    REQUIRE(stroke.heights[0].position.sourcePlane == 1);
    REQUIRE(stroke.heights[0].ticks == 23);
    auto paint = roundTrip(form.raster(area, image, true));
    REQUIRE(paint.size() == 2);
    const auto& mask = worldEdit<SelectLayoutMask>(paint[0]);
    REQUIRE(mask.bits == "1011");
    const auto& edit = worldEdit<EditSurface>(paint[1]);
    REQUIRE(edit.operation == SurfaceOperation::PaintUnderlay);
    REQUIRE(std::get<std::string>(edit.samples) == mask.name);
    REQUIRE(edit.value == 12);
    form.channel = LayoutMaskChannel::Grayscale;
    form.overlay = true;
    paint = roundTrip(form.raster(area, image, true));
    REQUIRE(worldEdit<SelectLayoutMask>(paint[0]).bits == "0010");
    REQUIRE(worldEdit<EditSurface>(paint[1]).operation == SurfaceOperation::PaintOverlay);
    form.threshold = 129;
    REQUIRE_THROWS(form.raster(area, image, true));
    REQUIRE_THROWS(form.raster(Area, image, false));
}

TEST_CASE("River controls replay through the same fitted corridor recipe as the agent", "[unit][world-tools]") {
    elforge::WorldContourForm form;
    form.points={{{.5f,1.f},32,1.5},{{3.f,3.f},35,2.}};
    form.kind=1;
    form.grade=true;
    form.overlay=3;
    form.underlay=1;
    form.depthTicks=2;
    form.collision=1;
    const auto commands=roundTrip({WorldCommand{form.command(Area)}});
    const auto& route=worldEdit<GradeCorridor>(commands.front());
    REQUIRE(route.contour);
    CHECK(route.contour->kind==ContourKind::River);
    CHECK(route.contour->collision==ContourCollision::Center);
    CHECK(route.contour->depthTicks==2);
    CHECK(route.contour->preserveOverlay);
    CHECK(route.contour->widths==std::vector<double>{1.5,2.});
    CHECK(route.line[0].center.x==127.5);
    CHECK(route.line[0].center.y==192);
    CHECK(route.line[1].heightTicks==35);
    CHECK(route.area.plane==2);
    CHECK(route.overlay==3);
    CHECK(route.underlay==1);
    REQUIRE_THROWS(form.command({0,0,2,2,0}));
    form.grade=false;
    CHECK(form.command(Area).contour->depthTicks==0);
}
