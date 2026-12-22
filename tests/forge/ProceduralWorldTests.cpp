#include <algorithm>
#include <cstdlib>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include "capture/SceneCapture.h"
#include "command/CommandReader.h"
#include "command/CommandWriter.h"
#include "definition/floor/FloorStore.h"
#include "definition/location/LocationStore.h"
#include "world/WorldSession.h"
#include "world/procedural/Contour.h"
#include "world/procedural/ProceduralTerrain.h"
#include "world/collision/Pathfinder.h"

namespace {
using namespace eld;
using namespace eld::forge;
using nlohmann::json;

constexpr int West = 11520;
constexpr int South = 11520;
const std::array<std::uint16_t,4> Regions{46260,46261,46516,46517};

json worldRecipe(json commands) {
    return {{"format","eldoria.forge"},{"version",1},{"target",{{"type","world"},{"regions",Regions}}},{"commands",commands}};
}

json landscape() {
    auto commands = json::array();
    for (auto id : Regions) commands.push_back({{"type","create_region"},{"id",id}});
    commands.push_back({
        {"type","terrain_profile"},{"area",{{"x",West},{"y",South},{"width",128},{"height",128}}},
        {"base_ticks",50},{"features",{{{"center",{West+64,South+65}},{"radii",{30,38}},{"delta_ticks",22}}}},
        {"noise",{{"seed",56},{"amplitude_ticks",4},{"octaves",2},{"wavelength",16}}}
    });
    commands.push_back({
        {"type","grade_corridor"},{"area",{{"x",West},{"y",South},{"width",128},{"height",128}}},
        {"line",{{West+4,South+17,30},{West+126,South+17,30}}},{"half_width",2},
        {"shoulder",6},{"overlay",5},{"solid",true}
    });
    commands.push_back({
        {"type","scatter"},{"area",{{"x",West+20},{"y",South+30},{"width",70},{"height",40}}},
        {"definitions",{1278,1280}},{"seed",12},{"count",15},{"spacing",2},
        {"constraints",{{"min_height_ticks",32},{"max_slope_ticks",6},{"rotations",{0,1,2,3}},
                         {"exclude",{{{"x",West+20},{"y",South+30},{"width",16},{"height",16}}}},
                         {"save_as","forest"}}}
    });
    commands.push_back({
        {"type","place_assembly"},
        {"parts",{{{"definition",2090},{"offset",{0,0,0}}},{{"definition",2090},{"offset",{0,2,0}}}}},
        {"anchors",{{{"position",{West+10,South+90,0}},{"turns",1}},{{"position",{West+30,South+90,0}}}}},
        {"name","Rock formation"},{"save_as","formations"}
    });
    return worldRecipe(commands);
}

const char* cachePath() { return std::getenv("ELDORIA_SCENERY_BASE"); }
}

TEST_CASE("Procedural profiles agree at region seams and grade samples in ticks", "[unit][forge-procedural]") {
    const ElevationSampler sample = [](auto) { return 50; };
    TerrainProfile full{{West,South,128,8,0},50,{{{West+64,South+4},46,6,35}},
                        TerrainNoise{.seed=42,.wavelength=8,.amplitudeTicks=2,.octaves=3}};
    auto west = full, east = full;
    west.area.width = east.area.width = 64;
    east.area.x += 64;
    const auto combined = profileStroke(full,sample).heights;
    auto partitioned = profileStroke(west,sample).heights;
    const auto other = profileStroke(east,sample).heights;
    partitioned.insert(partitioned.end(),other.begin(),other.end());
    const auto order = [](const auto& p) { return std::tuple{p.position.x,p.position.y,p.ticks}; };
    auto expected = combined;
    std::ranges::sort(expected,{},order);
    std::ranges::sort(partitioned,{},order);
    REQUIRE(std::ranges::equal(expected,partitioned,{},order,order));
    REQUIRE(combined.size() > 200);
    const GradeCorridor corridor{{West,South,128,8,0},{{{West,South+3},16},{{West+100,South+3},56}},2,1,0,5,true};
    const auto stroke = corridorStroke(corridor,{.underlay=1,.overlay=6},sample);
    const auto point = std::ranges::find_if(stroke.heights,[](auto p) {
        return p.position.x==West+50 && p.position.y==South+3;
    });
    REQUIRE(point != stroke.heights.end());
    CHECK(point->ticks == 36);
    REQUIRE_FALSE(stroke.surfaces.empty());
    CHECK(stroke.surfaces.front().paint.overlay == 6);
    CHECK(stroke.surfaces.front().solid == true);
    CHECK_THROWS_AS(corridorStroke({{West,South,1,1,0},{{{1,1},12},{{1,1},16}}},{},sample),ForgeError);
}

TEST_CASE("Fitted contours preserve the native footprint when clipped at a region seam", "[unit][forge-procedural]") {
    GradeCorridor river{{West+52,South,24,16,0},
        {{{West+53.,South+3.5},26},{{West+64.,South+12.5},28},{{West+75.,South+3.5},26}}};
    river.overlay=1;
    river.shoulder=2;
    auto& fit=river.contour.emplace();
    fit.kind=ContourKind::River;
    fit.widths={1,2,1};
    fit.collision=ContourCollision::Center;
    fit.depthTicks=3;
    const auto bare=[](auto){return ContourSource{40,0};};
    const auto plan=planContour(river,bare);
    REQUIRE(plan.partial>0);
    CHECK(plan.partial<plan.tiles.size());
    CHECK(plan.setSolid>0);
    CHECK(plan.setSolid<plan.tiles.size());
    CHECK(plan.clearSolid==0);
    CHECK(std::ranges::any_of(plan.stroke.heights,[](auto h){return h.ticks==23;}));
    CHECK(std::ranges::any_of(plan.stroke.heights,[](auto h){return h.ticks>28 && h.ticks<40;}));
    REQUIRE(plan.stroke.surfaces.size()==plan.tiles.size());
    for (std::size_t i=0; i<plan.tiles.size(); ++i) {
        const auto& tile=plan.tiles[i];
        const auto& surface=plan.stroke.surfaces[i];
        CHECK(tile.coverage!=0);
        CHECK(tile.shape<12);
        CHECK((tile.coverage==UINT64_MAX)==(tile.shape==0));
        CHECK(surface.paint.shape==tile.shape);
        CHECK(surface.paint.turn==tile.turn);
        CHECK(surface.paint.overlay==2);
        CHECK(surface.solid==tile.solid);
    }
    const auto key=[](auto t){return std::tuple{t.position.x,t.position.y,t.shape,t.turn,t.solid,t.coverage};};
    auto expected=plan.tiles;
    auto half=river;
    half.area.width=12;
    auto actual=planContour(half,bare).tiles;
    half.area.x+=12;
    const auto east=planContour(half,bare).tiles;
    actual.insert(actual.end(),east.begin(),east.end());
    std::ranges::sort(actual,{},key);
    std::ranges::sort(expected,{},key);
    CHECK(std::ranges::equal(expected,actual,{},key,key));

    fit.widths.pop_back();
    CHECK_THROWS_AS(planContour(river,bare),ForgeError);
    fit.widths.clear();
    fit.grade=false;
    CHECK_THROWS_AS(planContour(river,bare),ForgeError);
    fit.depthTicks=0;
    river.solid=false;
    CHECK_THROWS_AS(planContour(river,bare),ForgeError);
}

TEST_CASE("A fitted pond protects existing overlays and shared corners unless explicitly replaced", "[unit][forge-procedural]") {
    GradeCorridor pond{{West,South,10,10,0},{{{West+4.5,South+4.5},32}},3,1,0,5};
    auto& fit=pond.contour.emplace();
    fit.kind=ContourKind::River;
    fit.collision=ContourCollision::All;
    const auto occupied=[](auto p) {
        return ContourSource{40,std::uint8_t(p.x==West+4 && p.y==South+4 ? 4 : 0)};
    };
    const auto shared=[](auto h) {
        const auto p=h.position;
        return p.x>=West+4 && p.x<=West+5 && p.y>=South+4 && p.y<=South+5;
    };
    const auto keep=planContour(pond,occupied);
    REQUIRE(keep.preserved==1);
    CHECK(keep.overwritten==0);
    CHECK(keep.setSolid==keep.tiles.size()-1);
    CHECK(std::ranges::none_of(keep.stroke.heights,shared));
    CHECK(std::ranges::none_of(keep.stroke.surfaces,[](auto s) {
        return s.position.x==West+4 && s.position.y==South+4;
    }));
    fit.preserveOverlay=false;
    fit.collision=ContourCollision::Clear;
    const auto replace=planContour(pond,occupied);
    REQUIRE(replace.preserved==0);
    CHECK(replace.overwritten==1);
    CHECK(replace.clearSolid==keep.tiles.size());
    CHECK(std::ranges::count_if(replace.stroke.heights,shared)==4);
    fit.grade=false;
    fit.collision=ContourCollision::Keep;
    const auto paint=planContour(pond,occupied);
    CHECK(paint.stroke.heights.empty());
    CHECK(paint.setSolid+paint.clearSolid==0);
}

TEST_CASE("World raster recipes preserve southwest placement and north-up rows", "[unit][forge-procedural]") {
    const graphics::RgbaImage image{2,2,{{4,4,4,255},{6,6,6,255},{8,8,8,255},{14,14,14,0}}};
    const auto imported = importHeightmap(image,West+63,South,0,30);
    CHECK(imported.samples=="040608..");
    const auto heights = heightmapStroke(imported).heights;
    REQUIRE(heights.size()==3);
    CHECK(heights[0].position == world::TerrainLayerPosition{West+63,South+1,0});
    CHECK(heights[2].ticks==38);
    const auto mask = importLayoutMask(image,West,South,0,128,"yard");
    CHECK(mask.bits=="1110");
    CHECK(selectLayout(mask).size()==3);
    CHECK(importLayoutMask(image,West,South,0,6,"light",LayoutMaskChannel::Grayscale).bits=="0110");
    const auto output = exportHeightmap(imported.area,30,[](auto p){return 34+p.y-South;});
    CHECK(output.pixels[0].red==5);
    CHECK(output.pixels[2].red==4);
    CHECK_THROWS_AS(heightmapStroke({imported.area,0,"04ff"}),ForgeError);
    CHECK_THROWS_AS(exportHeightmap(imported.area,40,[](auto){return 30;}),ForgeError);
    const auto sample = worldRasterSample(imported.area,1,0,true);
    CHECK(sample.x==West+64);
    CHECK(sample.y==South+1);
}

TEST_CASE("Procedural world drafts replay native terrain and batched footprints across four regions",
          "[integration][native-cache][forge-procedural]") {
    if (!cachePath()) SKIP("Set ELDORIA_SCENERY_BASE to the World 005 cache");
    const auto before = cacheFingerprint(cachePath());
    const cache::Cache cache(cachePath());
    const assets::region::RegionStore store(cache);
    const location::LocationStore locations(cache);
    const floor::FloorStore floors(cache);
    const auto recipe = CommandReader{}.read(landscape().dump());
    const auto canonical = CommandWriter{}.write(recipe);
    REQUIRE(CommandWriter{}.write(CommandReader{}.read(canonical))==canonical);
    WorldSession first(cache,store,locations), second(cache,store,locations);
    first.execute(recipe,&floors);
    second.execute(CommandReader{}.read(canonical),&floors);
    REQUIRE(first.validate().valid());
    REQUIRE(first.drafts().size()==4);
    CHECK(first.selectionCounts().at("forest").placements==15);
    CHECK(first.selectionCounts().at("formations").placements==4);
    CHECK(first.groups().size()==2);
    for (auto id : Regions) {
        const auto a = first.exportRegion(id), b = second.exportRegion(id);
        CHECK(a.terrain==b.terrain);
        CHECK(a.locations==b.locations);
    }
    auto world = first.preview();
    const auto* west = world.region(Regions[0]);
    const auto* east = world.region(Regions[2]);
    REQUIRE(west);
    REQUIRE(east);
    for (int y=0; y<64; ++y) {
        const auto seam = west->plane(0).terrain().corner({64,y}).height;
        CHECK(seam==east->plane(0).terrain().corner({0,y}).height);
    }
    CHECK(west->collision.blocked({West+20,South+17,0}));
    const auto result = world::Pathfinder{}.findPath(world,{West+63,South+20,0},{West+64,South+20,0});
    CHECK(result.status==world::PathStatus::Success);
    const auto hash = first.exportRegion(Regions[0]).terrain;
    first.undo(world,{},[](auto){});
    CHECK_FALSE(first.dirty());
    first.redo(world,{},[](auto){});
    CHECK(first.exportRegion(Regions[0]).terrain==hash);
    CHECK(cacheFingerprint(cachePath())==before);
}

TEST_CASE("Rejected procedural commands roll back terrain, placements and selections",
          "[integration][native-cache][forge-procedural]") {
    if (!cachePath()) SKIP("Set ELDORIA_SCENERY_BASE to the World 005 cache");
    const cache::Cache cache(cachePath());
    const assets::region::RegionStore store(cache);
    const location::LocationStore locations(cache);
    const floor::FloorStore floors(cache);
    WorldSession session(cache,store,locations);
    const auto sequence = CommandReader{}.read(landscape().dump());
    session.execute(sequence,&floors);
    const auto before = session.exportRegion(Regions.front());
    const auto selectionCount = session.selectionCounts().size();
    const auto bad = worldRecipe(json::array({
        {{"type","terrain_profile"},{"area",{{"x",West+1},{"y",South+4},{"width",4},{"height",4}}},{"base_ticks",48}},
        {{"type","scatter"},{"area",{{"x",West+17},{"y",South+17},{"width",2},{"height",1}}},
         {"definitions",{1278}},{"count",2},{"constraints",{{"save_as","impossible"}}}}
    }));
    CHECK_THROWS_AS(session.execute(CommandReader{}.read(bad.dump()),&floors),ForgeError);
    CHECK(session.exportRegion(Regions[0]).terrain == before.terrain);
    CHECK(session.exportRegion(Regions[0]).locations == before.locations);
    CHECK(session.selectionCounts().size()==selectionCount);
    const auto replace = worldRecipe(json::array({
        {{"type","replace_locations"},{"selection","forest"},{"definition",1276}}
    }));
    REQUIRE_NOTHROW(session.execute(CommandReader{}.read(replace.dump()),&floors));
    CHECK(session.selectionCounts().at("forest").placements==15);
    const auto mismatch = worldRecipe(json::array({
        {{"type","replace_locations"},{"selection","forest"},{"definition",1281}}
    }));
    CHECK_THROWS_AS(session.execute(CommandReader{}.read(mismatch.dump()),&floors),ForgeError);
}
