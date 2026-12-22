#include <array>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "world/PlaytestSpawn.h"
#include <nlohmann/json.hpp>

#include "../support/CacheFixture.h"
#include "archive/ArchiveHashes.h"
#include "archive/ArchiveWriter.h"
#include "binary/ByteWriter.h"
#include "command/CommandReader.h"
#include "command/CommandWriter.h"
#include "world/WorldSession.h"

namespace {
using namespace eld;
using namespace eld::forge;
using namespace eld::assets::region;
using Json = nlohmann::json;

constexpr RegionId West = 0x5050, East = 0x5150;
constexpr int X = (East >> 8) * 64, Y = (East & 255) * 64 + 20;

cache::Cache makeCache(const test::CacheFixture& files) {
    using archive::ArchiveWriter;
    using archive::hashName;
    using binary::CompressionType;
    const auto cache = files.cache();
    auto config = cache.open(cache::IndexId::Config);
    auto maps = cache.open(cache::IndexId::Maps);
    // Two shape-10 definitions. The first occupies two east-west tiles.
    const ArchiveWriter definitions{{
        {hashName("loc.dat"), {0,2, 5,1,0,1,14,2,0, 1,2,0,1,10,0,1,0,0}},
        {hashName("loc.idx"), {0,2,0,7,0,9}},
        {hashName("flo.dat"), {0,1,1,0x86,0xa5,0x71,0}}, {hashName("flo.idx"), {0,1,0,5}}
    }};
    for (int id = 0; id < 5; ++id) {
        const auto bytes = id == 2 ? definitions.serialize() : std::vector<std::uint8_t>{0};
        REQUIRE(config.create({bytes,CompressionType::None}) == id);
    }

    // Equal-height bed and deck. Flag-only changes must update borrowed
    // collision even when no height or floor changes require a seam rebuild.
    binary::ByteWriter terrain, index;
    for (int level : {0,1}) {
        for (int tile = 0; tile < 64*64; ++tile) {
            terrain.writeU8(82);
            terrain.writeU8(1);
            terrain.writeU8(level ? 0 : 32);
        }
    }
    for (int tile = 0; tile < 2*64*64; ++tile) terrain.writeU8(0);
    for (const auto id : {West,East}) {
        index.writeU16(id);
        index.writeU16(maps.create({terrain.data(),CompressionType::Gzip}));
        index.writeU16(maps.create({{0},CompressionType::Gzip}));
        index.writeU8(0);
    }
    const ArchiveWriter metadata{{
        {hashName("map_index"),index.data()},
        {hashName("map_version"),std::vector<std::uint8_t>(8)},
        {hashName("map_crc"),std::vector<std::uint8_t>(16)}
    }};
    REQUIRE(config.create({metadata.serialize(),CompressionType::None}) == 5);
    REQUIRE(config.create({ArchiveWriter{}.serialize(),CompressionType::None}) == 6);
    return cache;
}

struct SeamFixture {
    test::CacheFixture files;
    cache::Cache source = makeCache(files);
    RegionStore regions{source};
    location::LocationStore definitions{source};
    WorldSession session{source,regions,definitions};
};

CommandSequence recipe(Json commands) {
    return CommandReader{}.read(Json{{"format","eldoria.forge"},{"version",1},
        {"target",{{"type","world"},{"regions",{West,East}}}},{"commands",commands}}.dump());
}

Json area(int x, int y, int plane, int width = 1) {
    return {{"x",x},{"y",y},{"plane",plane},{"width",width},{"height",1}};
}

Json assembly(int turns) {
    return {{"type","place_assembly"},{"rotate_footprints",true},
        {"anchors",{{{"position",{X,Y,0}},{"turns",turns}}}},
        {"parts",{{{"definition",0},{"offset",{0,0,0}}},{{"definition",1},{"offset",{-1,0,0}}}}},
        {"name","Steps"},{"save_as","steps"}};
}
}

TEST_CASE("Rectangular assembly turns match group edits and replay across a seam",
          "[forge][world-forge][world-tools][world-seams][forge-procedural]") {
    SeamFixture fixture;
    for (int turns : {1,2,3}) {
        CAPTURE(turns);
        auto direct = assembly(turns);
        auto initial = assembly(0);
        if (turns == 3) {
            direct["parts"][0]["rotation"] = 1;
            initial["parts"][0]["rotation"] = 1;
        }
        const auto canonical = CommandWriter{}.write(recipe({direct}));
        const auto replay = CommandReader{}.read(canonical);
        CHECK(CommandWriter{}.write(replay) == canonical);
        REQUIRE(Json::parse(canonical)["commands"][0].at("rotate_footprints") == true);

        WorldSession built(fixture.source,fixture.regions,fixture.definitions);
        WorldSession rotated(fixture.source,fixture.regions,fixture.definitions);
        built.execute(replay);
        rotated.execute(recipe({initial,{{"type","rotate"},{"origin",{X,Y,0}},
                                        {"selection","steps"},{"turns",turns}}}));
        REQUIRE(built.validate().valid());
        REQUIRE(built.groups() == rotated.groups());
        REQUIRE(built.groups().size() == 1);
        for (const auto id : built.groups().begin()->second.members) {
            CHECK(built.find(id) == rotated.find(id));
        }
        const auto actual = built.preview();
        const auto expected = rotated.preview();
        for (const auto id : {West,East}) {
            CHECK(built.exportRegion(id).locations == rotated.exportRegion(id).locations);
            CHECK(actual.region(id)->collision == expected.region(id)->collision);
        }
        if (turns == 2) {
            REQUIRE(built.spawns(West).size() == 1);
            CHECK(built.spawns(West).front().position.x == 63);
            CHECK(actual.region(East)->collision.blocked({X,Y,0}));
            CHECK(actual.region(East)->collision.blocked({X+1,Y,0}));
            CHECK_FALSE(actual.region(East)->collision.blocked({X+2,Y,0}));
        }
    }
}

TEST_CASE("Legacy assembly recipes retain point-anchor rotation and canonical fields",
          "[forge][world-forge][world-tools][world-seams][forge-procedural]") {
    SeamFixture fixture;
    auto command = assembly(2);
    command.erase("rotate_footprints");
    command["parts"][1]["offset"] = {-3,0,0};
    const auto canonical = CommandWriter{}.write(recipe({command}));
    CHECK_FALSE(Json::parse(canonical)["commands"][0].contains("rotate_footprints"));
    fixture.session.execute(CommandReader{}.read(canonical));
    CHECK(fixture.session.spawns(West).empty());
    REQUIRE(fixture.session.spawns(East).size() == 2);
    CHECK(fixture.session.spawns(East).front().position.x == 0);
}

TEST_CASE("Changing a bridge refreshes borrowed clipping without rewriting its neighbor",
          "[forge][world-forge][world-tools][world-seams][specialists]") {
    SeamFixture fixture;
    auto& session = fixture.session;
    session.execute(recipe({
        {{"type","place"},{"definition",0},{"anchor",{X-1,Y,1}}},
        {{"type","set_flags"},{"area",area(X-1,Y,0)},{"value",tileFlagMask(TileFlag::Bridge)}}
    }));
    const auto copy = recipe({{{"type","copy_plane"},{"region",West},{"source",0},{"destination",1}}});
    auto live = session.preview();
    const auto checkPlane = [&](int plane) {
        const auto cold = session.preview();
        for (const auto id : {West,East}) {
            const int x = id == West ? X-1 : X;
            CHECK(live.region(id)->collision.blocked({x,Y,plane}));
            CHECK_FALSE(live.region(id)->collision.blocked({x,Y,1-plane}));
            CHECK(live.region(id)->collision == cold.region(id)->collision);
        }
        REQUIRE(live.region(West)->locations().size() == 1);
        CHECK(live.region(West)->locations().front().sourcePlane == 1);
        CHECK(live.region(West)->locations().front().tile.plane == plane);
        CHECK(playtestSpawn(*live.region(West),{X-1,Y,1}) == (world::TilePosition{X-1,Y,plane}));
        CHECK_FALSE(playtestSpawn(*live.region(West),{X,Y,1}));
        CHECK(session.sourceRegion(East) == *fixture.regions.read(East));
    };
    checkPlane(1);
    const auto generation = session.generation();
    const std::array guard{world::TilePosition{X,Y,0}};
    CHECK_THROWS_AS(session.execute(copy,live,nullptr,guard),ForgeError);
    CHECK(session.generation() == generation);
    checkPlane(1);

    const auto changed = session.execute(copy,live);
    CHECK(changed.contains(East));
    CHECK(session.terrainRegions() == std::set<RegionId>{West});
    checkPlane(0);
    const auto publish = [&](AuthoringRegionUpdate update) {
        for (auto& region : update.regions) live.insertRegion(std::move(region));
    };
    session.undo(live,{},publish);
    checkPlane(1);
    session.redo(live,{},publish);
    checkPlane(0);
    session.execute(recipe({{{"type","set_flags"},{"area",area(X-1,Y,1)},{"value",0}}}),live);
    checkPlane(1);
}

TEST_CASE("Upper-layer seam walls move both edge directions when a bridge is flagged",
          "[forge][world-forge][world-tools][world-seams]") {
    SeamFixture fixture;
    auto& session = fixture.session;
    session.execute(recipe({{{"type","place"},{"definition",1},{"anchor",{X,Y,2}},{"shape",0}}}));
    auto live = session.preview();
    REQUIRE(live.region(West)->collision.blocksOwnEdge({X-1,Y,2},1,0));
    const auto changed = session.execute(recipe({{{"type","set_flags"},{"area",area(X,Y,1)},
                                                  {"value",tileFlagMask(TileFlag::Bridge)}}}),live);
    REQUIRE(changed.contains(West));
    CHECK(live.region(West)->collision.blocksOwnEdge({X-1,Y,1},1,0));
    CHECK(live.region(East)->collision.blocksOwnEdge({X,Y,1},-1,0));
    CHECK_FALSE(live.region(West)->collision.blocksOwnEdge({X-1,Y,2},1,0));
    CHECK_FALSE(live.region(East)->collision.blocksOwnEdge({X,Y,2},-1,0));
    CHECK(session.spawns(East).front().level == 2);
}

TEST_CASE("A scatter footprint cannot overlap or block a protected tile across a seam",
          "[forge][world-forge][world-tools][world-seams][forge-procedural]") {
    SeamFixture fixture;
    auto& session = fixture.session;
    const auto scatter = recipe({{{"type","scatter"},{"area",area(X-1,Y,0,2)},{"definitions",{0}},
        {"seed",41},{"count",1},{"constraints",{{"rotations",{0}},{"save_as","fence"}}}}});
    const std::array guard{world::TilePosition{X,Y,0}};
    CHECK_THROWS_AS(session.execute(scatter,nullptr,guard),ForgeError);
    CHECK_FALSE(session.dirty());
    session.execute(scatter);
    auto live = session.preview();
    REQUIRE(live.region(East)->collision.blocked(guard.front()));
    REQUIRE(session.spawns(East).empty());
    const auto next = session.nextId();
    CHECK_THROWS_AS(session.execute(scatter,live),ForgeError);
    CHECK(session.nextId() == next);
    REQUIRE(session.selectionCounts().at("fence").placements == 1);
    session.execute(recipe({{{"type","remove"},{"selection","fence"}}}),live);
    CHECK_FALSE(live.region(East)->collision.blocked(guard.front()));
    CHECK_FALSE(session.dirty());
}

TEST_CASE("Explicit seam elevations preserve occupied decks and offset implicit upper corners",
          "[forge][world-forge][world-tools][world-seams]") {
    SeamFixture fixture;
    auto& session = fixture.session;
    const auto height = [](int plane, int ticks) {
        return recipe({{{"type","set_height"},{"area",area(X,Y,plane)},{"height_ticks",ticks}}});
    };
    // An explicit one-tick offset is reserved by the 317 codec.
    CHECK_THROWS_AS(session.execute(height(0,31)),ForgeError);
    CHECK_FALSE(session.dirty());
    auto live = session.preview();
    session.execute(height(0,30),live);
    CHECK(session.sourceRegion(East).tile(1,{0,20}).height == -32*8);
    session.execute(height(1,34),live);
    REQUIRE(session.validate().valid());
    const std::array ticks{30,34,64,94};
    for (int plane = 0; plane < 4; ++plane) {
        const auto expected = ticks[plane]/16.f;
        CHECK(live.region(West)->plane(plane).terrain().corner({64,20}).height == expected);
        CHECK(live.region(East)->plane(plane).terrain().corner({0,20}).height == expected);
    }
    CHECK(session.sourceRegion(West) == *fixture.regions.read(West));
}
