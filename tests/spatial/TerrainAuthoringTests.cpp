#include "live/LiveWorkspace.h"
#include <thread>
#include "inspection/WorldInspection.h"
#include <nlohmann/json.hpp>
#include <catch2/catch_test_macros.hpp>

#include "RegionCodecFixture.h"
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <array>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <optional>
#include <stdexcept>

#include "archive/ArchiveHashes.h"
#include "binary/ByteWriter.h"
#include "cache/Cache.h"
#include "cache/Sector.h"
#include "command/CommandExecutor.h"
#include "command/CommandReader.h"
#include "command/CommandWriter.h"
#include "definition/floor/FloorStore.h"
#include "world/WorldSession.h"
#include "world/region/WorldRevisions.h"
#include "world/terrain/TerrainEditing.h"
#include "world/WorldStreamer.h"
#include "world/collision/Pathfinder.h"

namespace {
namespace fs = std::filesystem;
using eld::binary::ByteWriter;
using eld::binary::CompressionType;
using eld::world::TerrainLayerPosition;
using eld::world::TilePosition;
using eld::world::World;
using eld::assets::region::Region;
using namespace eld::forge;

constexpr int Seam = 5184;
constexpr std::uint16_t SW = 20560;
constexpr std::uint16_t SE = 20816;
constexpr std::uint16_t NW = 20561;
constexpr std::uint16_t NE = 20817;
constexpr auto Regions = std::array{SW, NW, SE, NE};
constexpr TerrainLayerPosition SeamCorner{Seam, Seam, 0};
constexpr TerrainLayerPosition BridgeBed{Seam + 5, Seam + 5, 0};

std::vector<std::uint8_t> archive(
    std::initializer_list<std::pair<std::string_view, std::vector<std::uint8_t>>> files)
{
    ByteWriter table;
    ByteWriter data;
    table.writeU16(files.size());
    for (const auto& [name, bytes] : files) {
        table.writeU32(eld::archive::hashName(name));
        table.writeU24(bytes.size());
        table.writeU24(bytes.size());
        data.writeBytes(bytes);
    }
    ByteWriter result;
    result.writeU24(table.size() + data.size());
    result.writeU24(table.size() + data.size());
    result.writeBytes(table.data());
    result.writeBytes(data.data());
    return result.takeData();
}

std::vector<std::uint8_t> nativeTerrain(std::uint16_t region)
{
    ByteWriter writer;
    for (int plane = 0; plane < 4; ++plane) {
        for (int x = 0; x < 64; ++x) {
            for (int y = 0; y < 64; ++y) {
                if (plane == 0) {
                    writer.writeU8(110); // raw underlay 29
                    writer.writeU8(1);
                    writer.writeU8(region == NE && (x == 5 || x == 6) && (y == 5 || y == 6) ? 132 : 32);
                } else if (plane == 1 && region == NE && x == 5 && y == 5) {
                    writer.writeBytes(std::vector<std::uint8_t>{2, 34, 51, 1, 20});
                } else {
                    writer.writeU8(0);
                }
            }
        }
    }
    return writer.takeData();
}

class CacheFixture {
public:
    CacheFixture()
    {
        auto pattern = (fs::temp_directory_path() / "eldoria-terrain-test-XXXXXX").string();
        const char* created = ::mkdtemp(pattern.data());
        REQUIRE(created);
        directory = created;
        fs::create_directory(directory / "base");
        for (const auto* extension : {"dat", "idx0", "idx1", "idx2", "idx3", "idx4"}) {
            std::ofstream file(directory / "base" / (std::string("main_file_cache.") + extension), std::ios::binary);
            REQUIRE(file);
        }

        const eld::cache::Cache cache(directory / "base");
        auto config = cache.open(eld::cache::IndexId::Config);
        auto maps = cache.open(eld::cache::IndexId::Maps);
        for (int id = 0; id < 5; ++id) {
            if (id == 2) {
                config.create({archive({{"loc.dat", {0, 2, 17, 0, 0}},
                                        {"loc.idx", {0, 2, 0, 2, 0, 1}},
                                        {"flo.dat", {0, 1, 1, 0x86, 0xa5, 0x71, 0}},
                                        {"flo.idx", {0, 1, 0, 5}}}), CompressionType::None});
            } else {
                config.create({{0}, CompressionType::None});
            }
        }

        ByteWriter index;
        for (const auto region : Regions) {
            std::vector<eld::assets::region::Region::Location> locations;
            if (region == SW) locations.push_back({0, 0, {63, 63}, 10, 0});
            if (region == NE) locations.push_back({1, 0, {0, 1}, 0, 0});
            index.writeU16(region);
            index.writeU16(maps.create({nativeTerrain(region), CompressionType::Gzip}));
            index.writeU16(maps.create({region_fixture::encodeLocations(locations), CompressionType::Gzip}));
            index.writeU8(0);
        }
        config.create({archive({{"map_index", index.data()},
                                {"map_version", std::vector<std::uint8_t>(16)},
                                {"map_crc", std::vector<std::uint8_t>(32)}}), CompressionType::None});

        // Live world capture initializes the native texture archive.
        // This synthetic terrain fixture does not require textures.
        config.create({archive({}), CompressionType::None});
    }

    ~CacheFixture()
    {
        std::error_code ignored;
        fs::remove_all(directory, ignored);
    }

    fs::path directory;
};

struct Session {
    CacheFixture fixture;
    eld::cache::Cache cache{fixture.directory / "base"};
    eld::assets::region::RegionStore maps{cache};
    eld::location::LocationStore locations{cache};
    std::unique_ptr<TerrainEditing> authoring = makeTerrainEditing(maps, locations);
    World world;

    Session()
    {
        const eld::world::RegionLoader loader(maps, locations);
        for (const auto region : Regions) world.insertRegion(loader.load(*maps.read(region)));
    }

    void apply(const TerrainEdit& edit)
    {
        authoring->apply(edit, world, {}, {}, [&](AuthoringRegionUpdate update) {
            for (auto& region : update.regions) world.insertRegion(std::move(region));
        });
    }

    std::map<std::uint16_t, std::vector<std::uint8_t>> nativePayloads() const
    {
        std::map<std::uint16_t, std::vector<std::uint8_t>> payloads;
        const auto index = maps.index();
        const auto files = cache.open(eld::cache::IndexId::Maps);
        for (const auto id : authoring->editedRegions()) {
            const auto source = files.get(index.find(id)->terrainFileId).decodedBytes();
            payloads.emplace(id, eld::assets::region::RegionEncoder{}.encode(source, *authoring->terrain(id)).terrain);
        }
        return payloads;
    }

    fs::path stagePayloads() const
    {
        auto output = fixture.directory / "revision";
        fs::copy(fixture.directory / "base", output, fs::copy_options::recursive);
        const eld::cache::Cache clone(output);
        auto store = clone.open(eld::cache::IndexId::Maps);
        const auto index = eld::assets::region::RegionStore(cache).index();
        for (auto& [region, bytes] : nativePayloads()) {
            const auto* entry = index.find(region);
            REQUIRE(entry);
            store.update(entry->terrainFileId, {std::move(bytes), CompressionType::Gzip});
        }
        return output;
    }
};

TerrainStroke stroke(TerrainBrushOperation operation, double x, double y, double strength = .125)
{
    TerrainStroke result;
    result.generation = 7;
    result.brush.operation = operation;
    result.brush.radius = .25;
    result.brush.strength = strength;
    result.dabs.push_back({x, y});
    return result;
}

TerrainEdit reversed(TerrainEdit edit)
{
    for (auto& corner : edit.corners) std::swap(corner.beforeTicks, corner.afterTicks);
    for (auto& cell : edit.cells) std::swap(cell.before, cell.after);
    return edit;
}

bool error(const TerrainPreview& preview)
{
    return std::ranges::any_of(preview.findings, [](const auto& finding) {
        return finding.kind == TerrainFinding::Kind::Error;
    });
}

std::vector<std::uint8_t> readTerrainPayload(const eld::cache::Cache& cache, std::uint16_t id)
{
    const auto index = eld::assets::region::RegionStore(cache).index();
    const auto* entry = index.find(id);
    REQUIRE(entry);
    return cache.open(eld::cache::IndexId::Maps).get(entry->terrainFileId).decodedBytes();
}

int height(const Region& terrain, int x, int y, int sourcePlane = 0)
{
    return -terrain.tile(sourcePlane, {x % 64, y % 64}).height / 8;
}
} // namespace

TEST_CASE("RegionLoader preserves four native planes and their shared terrain corners", "[world-region]")
{
    const Session session;
    auto native = *session.maps.read(NE);
    native.tile(3, {5, 5}) = {.height = -2048, .underlay = 12, .overlay = 34,
                             .shape = 11, .rotation = 3, .flags = 0x3d};
    const auto region = eld::world::RegionLoader(session.maps, session.locations).load(native);
    REQUIRE(region.id == native.id);
    REQUIRE(region.planes().size() == 4);
    CHECK_THROWS_AS(region.plane(4), std::out_of_range);
    const auto floor = [](std::uint8_t id) -> std::optional<eld::world::FloorId> {
        if (id == 0) return std::nullopt;
        return static_cast<eld::world::FloorId>(id - 1);
    };

    for (std::size_t level = 0; level < region.planes().size(); ++level) {
        CAPTURE(level);
        const auto& plane = region.plane(level);
        const auto& terrain = plane.terrain();
        CHECK(plane.level() == level);
        CHECK(terrain.tiles().size() == 64 * 64);
        CHECK(terrain.corners().size() == 65 * 65);
        CHECK_THROWS_AS(terrain.tile({64, 0}), std::out_of_range);
        CHECK_THROWS_AS(terrain.corner({0, 65}), std::out_of_range);

        const auto& tile = terrain.tile({5, 5});
        const auto& source = native.tile(level, {5, 5});
        CHECK(tile.position == eld::world::Position{5, 5});
        CHECK(tile.corners == std::array<eld::world::Position, 4>{{{5, 5}, {6, 5}, {6, 6}, {5, 6}}});
        CHECK(&terrain.corner(tile.corners[1]) == &terrain.corner(terrain.tile({6, 5}).corners[0]));
        CHECK(&terrain.corner(tile.corners[2]) == &terrain.corner(terrain.tile({5, 6}).corners[1]));
        CHECK(&terrain.corner(tile.corners[2]) == &terrain.corner(terrain.tile({6, 6}).corners[0]));
        CHECK(terrain.corner(tile.corners[0]).position == tile.position);
        CHECK(terrain.corner(tile.corners[0]).height == -float(source.height) / 128.0f);
        CHECK(tile.surface.underlay == floor(source.underlay));
        CHECK(tile.surface.overlay == floor(source.overlay));
        CHECK(tile.surface.shape == source.shape);
        CHECK(eld::world::quarterTurns(tile.surface.rotation) == source.rotation);
        CHECK(tile.flags.solid == source.hasFlag(eld::assets::region::TileFlag::Solid));
        CHECK(tile.flags.bridge == source.hasFlag(eld::assets::region::TileFlag::Bridge));
        CHECK(tile.flags.roof == source.hasFlag(eld::assets::region::TileFlag::Roof));
        CHECK(tile.flags.forceLevelZero == source.hasFlag(eld::assets::region::TileFlag::ForceLevelZero));
        CHECK(tile.flags.lowMemoryHidden == source.hasFlag(eld::assets::region::TileFlag::LowMemoryHidden));
        CHECK(tile.flags.unknown20 == source.hasFlag(eld::assets::region::TileFlag::Unknown20));
        CHECK(tile.scenePlane == (level == 0 ? 0 : level - 1));
        const auto& west = session.world.region(NW)->plane(level).terrain();
        CHECK(west.corner({64, 5}).height == terrain.corner({0, 5}).height);
    }
}

TEST_CASE("WorldStreamer owns and releases loaded four-plane regions across windows", "[world-region]")
{
    const Session session;
    World world;
    eld::world::WorldStreamer streamer(world, session.maps, session.locations);
    const auto first = streamer.update({Seam, Seam, 0});
    CHECK(first.failures.empty());
    CHECK(first.loaded.size() == Regions.size());
    REQUIRE(world.loadedRegionCount() == Regions.size());
    CHECK(world.region(NE)->plane(3).terrain().corners().size() == 65 * 65);
    CHECK(world.canMove({Seam - 1, Seam - 2, 0}, {Seam, Seam - 2, 0}));

    const auto distant = streamer.update({Seam + 512, Seam, 0});
    CHECK(distant.unloaded.size() == Regions.size());
    CHECK(world.loadedRegionCount() == 0);
    CHECK_FALSE(world.canMove({Seam - 1, Seam - 2, 0}, {Seam, Seam - 2, 0}));

    const auto returned = streamer.update({Seam, Seam, 0});
    CHECK(returned.loaded.size() == Regions.size());
    REQUIRE(world.region(NE));
    CHECK(world.region(NE)->collision == session.world.region(NE)->collision);
}

TEST_CASE("An authored corner joins four native regions and reopens at the same height")
{
    Session session;
    const auto command = stroke(TerrainBrushOperation::Raise, Seam, Seam);
    const auto preview = session.authoring->preview(command, session.world, {}, {});
    REQUIRE_FALSE(error(preview));
    CHECK(preview.generation == 7);
    REQUIRE(preview.edit.corners.size() == 4); // Three empty source layers retain their native relative height.
    CHECK(preview.edit.corners.front().position == SeamCorner);
    CHECK(preview.edit.corners.front().beforeTicks == 32);
    CHECK(preview.edit.corners.front().afterTicks == 34);
    CHECK(preview.dependencies.nativeRegions == std::set<std::uint16_t>{NE});
    CHECK(preview.dependencies.loadedRegions == std::set<std::uint16_t>{SW, NW, SE, NE});
    REQUIRE(preview.support.size() == 1);
    CHECK(preview.support.front().beforeHeight == 2);
    CHECK(preview.support.front().afterHeight == 2.03125f);
    CHECK(session.nativePayloads().empty());
    REQUIRE_THROWS(session.authoring->apply(preview.edit, session.world, {}, {}, [](AuthoringRegionUpdate) {
        throw std::runtime_error("Could not prepare editor resources");
    }));
    CHECK(session.nativePayloads().empty());

    session.apply(preview.edit);
    const auto joined = [&](const World& world) {
        const auto sw = world.region(SW)->cornerHeights({Seam - 1, Seam - 1, 0});
        const auto nw = world.region(NW)->cornerHeights({Seam - 1, Seam, 0});
        const auto se = world.region(SE)->cornerHeights({Seam, Seam - 1, 0});
        const auto ne = world.region(NE)->cornerHeights(SeamCorner);
        CHECK(sw.northeast == 2.125f);
        CHECK(nw.southeast == sw.northeast);
        CHECK(se.northwest == sw.northeast);
        CHECK(ne.southwest == sw.northeast);
    };
    joined(session.world);

    const auto encoded = session.nativePayloads();
    REQUIRE(encoded.size() == 1);
    CHECK(readTerrainPayload(session.cache, NE) == nativeTerrain(NE));
    const eld::cache::Cache output(session.stagePayloads());
    const eld::assets::region::RegionStore savedMaps(output);
    CHECK(readTerrainPayload(output, NE) == encoded.at(NE));
    CHECK(readTerrainPayload(output, SW) == readTerrainPayload(session.cache, SW));

    World cold;
    const eld::world::RegionLoader reopened(savedMaps, session.locations);
    for (const auto region : Regions) cold.insertRegion(reopened.load(*savedMaps.read(region)));
    joined(cold);

    const eld::world::TerrainSource committed = [&](std::uint16_t region) {
        return session.authoring->terrain(region);
    };
    World streamed;
    eld::world::WorldStreamer streamer(streamed, session.maps, session.locations, {}, committed);
    CHECK(streamer.update({Seam, Seam, 0}).failures.empty());
    joined(streamed);

    CHECK_THROWS(session.apply(preview.edit));
    session.apply(reversed(preview.edit));
    CHECK(session.nativePayloads().empty());
    session.apply(preview.edit);
    CHECK(session.nativePayloads() == encoded);
}

TEST_CASE("Deterministic terrain dabs raise lower flatten and smooth from the shared corner snapshot")
{
    Session session;
    auto raise = stroke(TerrainBrushOperation::Raise, Seam, Seam, .03125);
    raise.dabs.push_back(raise.dabs.front()); // Two half-tick dabs must quantize only once.
    const auto alias = session.authoring->preview(raise, session.world, {}, {});
    REQUIRE_FALSE(error(alias));
    REQUIRE(alias.edit.corners.size() == 4);
    CHECK(alias.edit.corners.front().afterTicks == 33);
    session.apply(alias.edit);

    const auto lower = session.authoring->preview(stroke(TerrainBrushOperation::Lower, Seam, Seam, .0625),
                                                  session.world, {}, {});
    REQUIRE_FALSE(error(lower));
    session.apply(lower.edit);
    CHECK(session.nativePayloads().empty());

    auto flatten = stroke(TerrainBrushOperation::Flatten, Seam, Seam, 0.5);
    flatten.brush.flattenTicks = 40;
    const auto flattened = session.authoring->preview(flatten, session.world, {}, {});
    REQUIRE_FALSE(error(flattened));
    REQUIRE(flattened.edit.corners.size() == 4);
    CHECK(flattened.edit.corners.front().afterTicks == 36);
    session.apply(flattened.edit);

    auto smooth = stroke(TerrainBrushOperation::Smooth, Seam, Seam, 1);
    smooth.brush.radius = 1.1;
    smooth.brush.falloff = TerrainFalloff::Constant;
    const auto smoothed = session.authoring->preview(smooth, session.world, {}, {});
    REQUIRE_FALSE(error(smoothed));
    session.apply(smoothed.edit);
    CHECK(height(*session.authoring->terrain(NE), Seam, Seam) == 33);
    CHECK(height(*session.authoring->terrain(NE), Seam + 1, Seam) == 33);
    CHECK(height(*session.authoring->terrain(NW), Seam - 1, Seam) == 33);
    CHECK(height(*session.authoring->terrain(SE), Seam, Seam - 1) == 33);
    CHECK(height(*session.authoring->terrain(NE), Seam + 1, Seam + 1) == 32);
}

TEST_CASE("Native terrain paint and explicit clipping reopen and preserve wall edges and protected footing")
{
    Session session;
    const TilePosition target{Seam, Seam + 2, 0};
    auto paint = stroke(TerrainBrushOperation::Paint, target.x + .5, target.y + .5);
    paint.brush.paint = {49, 77, 7, eld::world::QuarterTurn::Two};
    const auto painted = session.authoring->preview(paint, session.world, {}, {});
    REQUIRE_FALSE(error(painted));
    REQUIRE(painted.edit.cells.size() == 1);
    CHECK(painted.dependencies.renderNeighbors.contains(NW));
    session.apply(painted.edit);
    CHECK_FALSE(session.world.region(NE)->collision.blocked(target));

    const auto adjacentWall = stroke(TerrainBrushOperation::Paint, Seam + .5, Seam + 1.5);
    auto wallPaint = adjacentWall;
    wallPaint.brush.paint.underlay = 51;
    const auto wallPreview = session.authoring->preview(wallPaint, session.world, {}, {});
    REQUIRE_FALSE(error(wallPreview));
    CHECK(std::ranges::any_of(wallPreview.blockedEdges, [](const auto& edge) {
        return edge.from == TilePosition{Seam, Seam + 1, 0} && edge.to == TilePosition{Seam - 1, Seam + 1, 0};
    }));

    const auto clip = stroke(TerrainBrushOperation::SetSolid, target.x + .5, target.y + .5);
    const std::array protectedTiles{target};
    CHECK(error(session.authoring->preview(clip, session.world, {}, protectedTiles)));
    const auto clipped = session.authoring->preview(clip, session.world, {}, {});
    REQUIRE_FALSE(error(clipped));
    CHECK(clipped.blocked == std::vector{target});
    CHECK_THROWS(session.authoring->apply(clipped.edit, session.world, {}, protectedTiles,
                                         [](AuthoringRegionUpdate) { FAIL("Protected edit published"); }));
    const auto source = TilePosition{Seam - 1, Seam + 2, 0};
    CHECK(session.world.canMove(source, target));
    session.apply(clipped.edit);
    CHECK_FALSE(session.world.canMove(source, target));

    const eld::cache::Cache output(session.stagePayloads());
    const eld::assets::region::RegionStore savedMaps(output);
    const auto& saved = savedMaps.read(NE)->tile(0, {0, 2});
    CHECK(saved.underlay == 49);
    CHECK(saved.overlay == 77);
    CHECK(saved.shape == 7);
    CHECK(saved.rotation == 2);
    CHECK(saved.hasFlag(eld::assets::region::TileFlag::Solid));
    CHECK(eld::world::RegionLoader(savedMaps, session.locations).load(*savedMaps.read(NE)).collision == session.world.region(NE)->collision);

    session.apply(reversed(clipped.edit));
    CHECK(session.world.canMove(source, target));
    paint.brush.paint = {};
    paint.brush.paint.overlay = 0;
    const auto cleared = session.authoring->preview(paint, session.world, {}, {});
    REQUIRE_FALSE(error(cleared));
    CHECK(cleared.edit.cells.front().after == TerrainCellFields{49, 0, 0, eld::world::QuarterTurn::Zero, 0});
    session.apply(cleared.edit);
    CHECK(session.authoring->terrain(NE)->tile(0, {0, 2}).overlay == 0);
}

TEST_CASE("Ground edits preserve an occupied bridge layer and can reject an unrepresentable fixed deck offset")
{
    Session session;
    const auto at = BridgeBed;
    const std::array protectedTiles{TilePosition{at.x, at.y, 0}};
    auto raise = stroke(TerrainBrushOperation::Raise, at.x, at.y, .125);
    const auto safe = session.authoring->preview(raise, session.world, {}, protectedTiles);
    REQUIRE_FALSE(error(safe));
    REQUIRE(safe.edit.corners.size() == 1);
    session.apply(safe.edit);
    CHECK(height(*session.authoring->terrain(NE), at.x, at.y) == 134);
    CHECK(height(*session.authoring->terrain(NE), at.x, at.y, 1) == 152);
    const auto& runtime = *session.world.region(NE);
    CHECK(runtime.tile({at.x, at.y, 1}).scenePlane == 0);

    raise.brush.strength = 17.0 / 16;
    const auto impossible = session.authoring->preview(raise, session.world, {}, protectedTiles);
    REQUIRE(error(impossible));
    CHECK(impossible.findings.back().position == TerrainLayerPosition{at.x, at.y, 1});
    CHECK(height(*session.authoring->terrain(NE), at.x, at.y, 1) == 152);
    CHECK_THROWS(session.apply(impossible.edit));
}

TEST_CASE("Terrain radius and falloff produce deterministic sample strength across a seam")
{
    Session session;
    auto raise = stroke(TerrainBrushOperation::Raise, Seam, Seam - 8, .5);
    raise.brush.radius = 3;
    raise.brush.falloff = TerrainFalloff::Smooth;
    const auto first = session.authoring->preview(raise, session.world, {}, {});
    const auto second = session.authoring->preview(raise, session.world, {}, {});
    REQUIRE_FALSE(error(first));
    REQUIRE(second.edit.corners.size() == first.edit.corners.size());
    for (std::size_t i = 0; i < first.edit.corners.size(); ++i) {
        CHECK(first.edit.corners[i].position == second.edit.corners[i].position);
        CHECK(first.edit.corners[i].afterTicks == second.edit.corners[i].afterTicks);
    }
    session.apply(first.edit);
    CHECK(height(*session.authoring->terrain(SE), Seam, Seam - 8) == 40);
    CHECK(height(*session.authoring->terrain(SW), Seam - 1, Seam - 8) == 38);
    CHECK(height(*session.authoring->terrain(SE), Seam + 3, Seam - 8) == 32);
    CHECK_FALSE(session.world.region(SE)->collision.blocked({Seam, Seam - 8, 0}));

    session.apply(reversed(first.edit));
    raise.brush.falloff = TerrainFalloff::Linear;
    const auto linear = session.authoring->preview(raise, session.world, {}, {});
    REQUIRE_FALSE(error(linear));
    session.apply(linear.edit);
    CHECK(height(*session.authoring->terrain(SW), Seam - 1, Seam - 8) == 37);
}

TEST_CASE("Steep terrain diagnostics remain separate from native walkability")
{
    Session session;
    const auto raise = stroke(TerrainBrushOperation::Raise, Seam, Seam - 8, .75);
    const auto preview = session.authoring->preview(raise, session.world, {}, {});
    REQUIRE_FALSE(error(preview));
    CHECK(std::ranges::any_of(preview.steep, [](const auto& cell) {
        return cell.position == TerrainLayerPosition{Seam, Seam - 8, 0} && cell.maxCardinalDeltaTicks == 12;
    }));
    CHECK(std::ranges::none_of(preview.blocked, [](const auto& tile) {
        return tile == TilePosition{Seam, Seam - 8, 0};
    }));
    session.apply(preview.edit);
    CHECK_FALSE(session.world.region(SE)->collision.blocked({Seam, Seam - 8, 0}));
}

TEST_CASE("Real terrain and scenery commands share history and publish one native revision")
{
    const bool missingTailByte = GENERATE(false, true);
    Session session;
    const std::vector<std::uint8_t> ownerPayload{7, 17, 29};
    auto models = session.cache.open(eld::cache::IndexId::Models);
    const auto owner = models.create({ownerPayload, CompressionType::None});
    const auto tailSector = models.get(owner).entry().firstSector;
    const auto baseData = session.fixture.directory / "base" / "main_file_cache.dat";
    const auto shortDataSize = tailSector * eld::cache::Sector::TotalSize +
        eld::cache::Sector::HeaderSize + ownerPayload.size() - missingTailByte;
    fs::resize_file(baseData, shortDataSize);
    std::ifstream input(baseData, std::ios::binary);
    const std::vector<std::uint8_t> originalData{std::istreambuf_iterator<char>(input), {}};
    REQUIRE(originalData.size() == shortDataSize);
    WorldRevisions revisions(session.fixture.directory / "workspace", session.fixture.directory / "base");
    WorldSession editor(session.maps, session.locations, revisions.identities(), revisions.nextId(),
                           revisions.groups(), revisions.nextGroupId(), session.authoring.get());
    const auto publish = [&](AuthoringRegionUpdate update) {
        for (auto& region : update.regions) session.world.insertRegion(std::move(region));
    };
    const TilePosition spawn{Seam + 2, Seam + 3, 0};
    const std::array protectedTiles{spawn};
    auto raise = stroke(TerrainBrushOperation::Raise, Seam, Seam);
    raise.generation = editor.generation();
    const auto candidate = editor.previewTerrain(raise, session.world, protectedTiles);
    REQUIRE_FALSE(error(candidate));
    editor.applyTerrain(candidate, session.world, protectedTiles, publish);

    auto clip = stroke(TerrainBrushOperation::SetSolid, Seam + .5, Seam + 2.5);
    clip.generation = editor.generation();
    editor.applyTerrain(editor.previewTerrain(clip, session.world, protectedTiles),
                        session.world, protectedTiles, publish);
    const auto placement = editor.placementAt(SW, 0);
    REQUIRE(placement);
    const auto moved = editor.at(*placement, {Seam + 2, Seam + 1, 0});
    editor.apply({*placement, moved}, session.world, protectedTiles, publish);
    CHECK_THROWS(editor.applyTerrain(candidate, session.world, protectedTiles, publish));
    editor.undo(session.world, protectedTiles, publish);
    CHECK(editor.find(placement->id) == placement);
    editor.undo(session.world, protectedTiles, publish);
    CHECK_FALSE(session.world.region(NE)->collision.blocked({Seam, Seam + 2, 0}));
    editor.redo(session.world, protectedTiles, publish);
    editor.redo(session.world, protectedTiles, publish);

    if (missingTailByte) {
        CHECK_THROWS_WITH(revisions.save(editor, session.world, spawn),
                          Catch::Matchers::ContainsSubstring("Cache sector is incomplete"));
        CHECK_FALSE(fs::exists(session.fixture.directory / "workspace" / "LATEST"));
        CHECK_FALSE(fs::exists(session.fixture.directory / "workspace" / "revision-000001"));
        return;
    }

    const auto saved = revisions.save(editor, session.world, spawn);
    const WorldRevisions reopened(session.fixture.directory / "workspace",
                                     session.fixture.directory / "base", saved);
    const eld::cache::Cache cache(reopened.cache());
    std::ifstream published(reopened.cache() / "main_file_cache.dat", std::ios::binary);
    std::vector<std::uint8_t> publishedPrefix(originalData.size());
    REQUIRE(published.read(reinterpret_cast<char*>(publishedPrefix.data()), publishedPrefix.size()));
    CHECK(publishedPrefix == originalData);
    CHECK(cache.open(eld::cache::IndexId::Models).get(owner).decodedBytes() == ownerPayload);
    CHECK(fs::file_size(baseData) == shortDataSize);
    const eld::assets::region::RegionStore maps(cache);
    const eld::location::LocationStore definitions(cache);
    const eld::world::RegionLoader loader(maps, definitions);
    const auto wetSide = loader.load(*maps.read(NE));
    const auto westSide = loader.load(*maps.read(SW));
    CHECK(wetSide.cornerHeights(SeamCorner).southwest == 2.125f);
    CHECK(westSide.cornerHeights({Seam - 1, Seam - 1, 0}).northeast == 2.125f);
    CHECK(wetSide.collision == session.world.region(NE)->collision);
    CHECK(wetSide.collision.blocked({Seam, Seam + 2, 0}));
    CHECK(readTerrainPayload(cache, NW) == readTerrainPayload(session.cache, NW));
    CHECK(readTerrainPayload(session.cache, NE) == nativeTerrain(NE));
    WorldSession recovered(maps, definitions, reopened.identities(), reopened.nextId());
    CHECK(recovered.find(placement->id) == moved);
}

TEST_CASE("World 005 publishes paint and a registered scenery group through one history",
          "[world005-joined-save]")
{
    const char* fixture = std::getenv("ELDORIA_WORLD005_JOINED_WORKSPACE");
    if (!fixture) {
        SKIP("Run the World 005 fixture staging script to opt in");
    }
    const auto workspace = fs::canonical(fixture);
    REQUIRE(workspace.filename() == "workspace");
    REQUIRE(workspace.parent_path().filename().string().starts_with("review."));
    REQUIRE(fs::is_regular_file(workspace.parent_path() / "parent-before.json"));
    const auto parent = workspace / "revision-000001";
    const auto child = workspace / "revision-000002";
    const auto contents = [](const fs::path& file) {
        std::ifstream stream(file, std::ios::binary);
        REQUIRE(stream.is_open());
        return std::string(std::istreambuf_iterator<char>(stream), {});
    };
    const auto snapshotParent = [&] {
        std::map<fs::path, std::string> files;
        for (const auto& entry : fs::recursive_directory_iterator(parent)) {
            if (entry.is_regular_file()) {
                files.emplace(entry.path().lexically_relative(parent), contents(entry.path()));
            }
        }
        return files;
    };
    const auto checkStaging = [&](bool published) {
        for (const auto& entry : fs::directory_iterator(workspace)) {
            const auto name = entry.path().filename().string();
            CHECK_FALSE(name.starts_with(".save-"));
            CHECK_FALSE(name.starts_with(".latest-"));
            if (name.starts_with("revision-")) {
                CHECK((entry.path() == parent || (published && entry.path() == child)));
            }
        }
    };
    REQUIRE(contents(workspace / "LATEST") == "revision-000001\n");
    REQUIRE_FALSE(fs::exists(child));
    checkStaging(false);
    const auto parentBytes = snapshotParent();
    // The base is a sibling input, so default resolution must actually open LATEST.
    WorldRevisions publisher(workspace, parent / "cache");
    REQUIRE(publisher.revision() == "revision-000001");
    REQUIRE(publisher.cache() == fs::canonical(parent / "cache"));
    REQUIRE(publisher.groups().empty());

    const eld::cache::Cache originalCache(publisher.cache());
    const eld::assets::region::RegionStore maps(originalCache);
    const eld::location::LocationStore definitions(originalCache);
    const eld::world::RegionLoader loader(maps, definitions);
    World world;
    for (const auto id : Regions) world.insertRegion(loader.load(*maps.read(id)));
    auto authoring = makeTerrainEditing(maps, definitions);
    WorldSession editor(maps, definitions, publisher.identities(), publisher.nextId(),
                           publisher.groups(), publisher.nextGroupId(), authoring.get());
    const auto publishLive = [&](AuthoringRegionUpdate update) {
        for (auto& region : update.regions) world.insertRegion(std::move(region));
    };
    const TilePosition spawn{5214, 5174, 0};
    const std::array protectedTiles{spawn};
    const auto parentCollision = world.region(SE)->collision;
    REQUIRE_FALSE(parentCollision.blocked(spawn));
    const auto mapIndex = maps.index();
    const auto* entry = mapIndex.find(SE);
    REQUIRE(entry);
    REQUIRE(entry->terrainFileId == 32);
    REQUIRE(entry->locationFileId == 33);

    auto solid = stroke(TerrainBrushOperation::SetSolid, spawn.x + .5, spawn.y + .5);
    const auto openingGeneration = editor.generation();
    solid.generation = openingGeneration;
    solid.brush.solid = true;
    const auto blockedSpawn = editor.previewTerrain(solid, world, protectedTiles);
    REQUIRE(error(blockedSpawn));
    REQUIRE_THROWS(editor.applyTerrain(blockedSpawn, world, protectedTiles, publishLive));
    CHECK(editor.generation() == openingGeneration);
    CHECK_FALSE(editor.canUndo());
    CHECK(editor.terrainRegions().empty());
    CHECK(world.region(SE)->collision == parentCollision);

    const TerrainLayerPosition paintCell{5184, 5168, 0};
    auto paint = stroke(TerrainBrushOperation::Paint, paintCell.x + .5, paintCell.y + .5);
    paint.generation = editor.generation();
    paint.brush.paint.underlay = 49;
    auto preview = editor.previewTerrain(paint, world, protectedTiles);
    REQUIRE_FALSE(error(preview));
    REQUIRE(preview.edit.corners.empty());
    REQUIRE(preview.edit.cells.size() == 1);
    REQUIRE(preview.edit.cells.front().position == paintCell);
    REQUIRE(preview.edit.cells.front().before.underlay == 29);
    REQUIRE(preview.edit.cells.front().after.underlay == 49);
    editor.applyTerrain(std::move(preview), world, protectedTiles, publishLive);
    REQUIRE(editor.terrainRegions().size() == 1);
    REQUIRE(editor.terrainSnapshot(SE)->tile(0, {0, 48}).underlay == 49);
    REQUIRE(world.region(SE)->collision == parentCollision);

    const auto tree = editor.placementAt(SE, 0);
    REQUIRE(tree);
    const TerrainLayerPosition existingAnchor{5210, 5163, 0};
    REQUIRE(WorldSession::anchor(*tree) == existingAnchor);
    REQUIRE(tree->spawn.definitionId == 1276);
    const TerrainLayerPosition rockAnchor{5215, 5177, 0};
    const auto rock = editor.create(7253, 10, rockAnchor);
    REQUIRE(static_cast<std::uint64_t>(rock.id) == WorldSession::FirstNewId);
    REQUIRE(rock.spawn.rotation == 0);
    const auto group = editor.makeGroup("Alderfall rock witness", rockAnchor, {tree->id, rock.id});
    editor.applyEdit({{{std::nullopt, rock}}, {{std::nullopt, group}}}, world, protectedTiles, publishLive);
    const auto checkGroup = [&] {
        REQUIRE(editor.find(rock.id) == rock);
        REQUIRE(editor.find(tree->id) == tree);
        REQUIRE(editor.groupFor(rock.id));
        REQUIRE(*editor.groupFor(rock.id) == group);
    };
    checkGroup();
    editor.undo(world, protectedTiles, publishLive);
    CHECK_FALSE(editor.find(rock.id));
    CHECK(editor.groups().empty());
    CHECK(editor.terrainSnapshot(SE)->tile(0, {0, 48}).underlay == 49);
    editor.undo(world, protectedTiles, publishLive);
    CHECK_FALSE(editor.canUndo());
    CHECK(editor.terrainRegions().empty());
    CHECK(editor.terrainSnapshot(SE)->tile(0, {0, 48}).underlay == 29);
    editor.redo(world, protectedTiles, publishLive);
    CHECK_FALSE(editor.find(rock.id));
    CHECK(editor.terrainSnapshot(SE)->tile(0, {0, 48}).underlay == 49);
    editor.redo(world, protectedTiles, publishLive);
    CHECK_FALSE(editor.canRedo());
    checkGroup();

    // Diverge only the staged collision readback input. Both native payloads
    // have already been written and read back when this post-write check fails.
    const auto collision = world.region(SE)->collision;
    REQUIRE_FALSE(collision.blocked(spawn));
    world.region(SE)->collision.blockTile(spawn);
    std::string failure;
    try {
        static_cast<void>(publisher.save(editor, world, spawn));
    } catch (const std::runtime_error& exception) {
        failure = exception.what();
    }
    world.region(SE)->collision = collision;
    REQUIRE(failure == "Native collision readback differs in region 20816");
    CHECK(contents(workspace / "LATEST") == "revision-000001\n");
    CHECK_FALSE(fs::exists(child));
    CHECK(snapshotParent() == parentBytes);
    checkStaging(false);
    checkGroup();

    REQUIRE(publisher.save(editor, world, spawn) == "revision-000002");
    REQUIRE(contents(workspace / "LATEST") == "revision-000002\n");
    CHECK(snapshotParent() == parentBytes);
    checkStaging(true);
    const WorldRevisions reopened(workspace, parent / "cache");
    REQUIRE(reopened.revision() == "revision-000002");
    const eld::cache::Cache coldCache(reopened.cache());
    const eld::assets::region::RegionStore coldMaps(coldCache);
    const eld::location::LocationStore coldDefinitions(coldCache);
    WorldSession recovered(coldMaps, coldDefinitions, reopened.identities(), reopened.nextId(),
                              reopened.groups(), reopened.nextGroupId());
    CHECK(recovered.find(rock.id) == rock);
    CHECK(recovered.find(tree->id) == tree);
    REQUIRE(recovered.groupFor(rock.id));
    CHECK(*recovered.groupFor(rock.id) == group);
    CHECK(coldMaps.read(SE)->tile(0, {0, 48}).underlay == 49);
    CHECK(coldMaps.read(SE)->tile(0, {0, 48}).height == -68 * 8);
    CHECK(coldMaps.read(SE)->tile(0, {0, 48}).overlay == maps.read(SE)->tile(0, {0, 48}).overlay);
    CHECK(eld::world::RegionLoader(coldMaps, coldDefinitions).load(*coldMaps.read(SE)).collision == collision);
    CHECK(maps.read(SE)->tile(0, {0, 48}).underlay == 29);
    CHECK(contents(child / "spawn.txt") == contents(parent / "spawn.txt"));
    for (const auto* name : {"scenery-bindings.json", "scenery-bindings.sha256"}) {
        CHECK(fs::is_regular_file(child / name));
        if (fs::is_regular_file(child / name)) {
            CHECK(contents(child / name) == contents(parent / name));
        }
    }
}

TEST_CASE("World recipes replay cross-region terrain, surfaces and placements as one undoable draft", "[world-forge]")
{
    Session fixture;
    eld::floor::FloorStore floors(fixture.cache);
    const auto baseline = fixture.maps.read(NE);
    const auto westBefore = fixture.maps.read(NW);
    WorldSession session(fixture.maps, fixture.locations);
    const auto recipe = CommandReader{}.read(R"({
      "format":"eldoria.forge","version":1,"target":{"type":"world","regions":[20560,20561,20816,20817]},
      "commands":[
        {"type":"select_corners","save_as":"join","area":{"x":5183,"y":5184,"width":2,"height":2}},
        {"type":"flatten","selection":"join","height":2.125},
        {"type":"noise","selection":"join","strength":0.25,"seed":128},
        {"type":"erode","selection":"join","strength":0.25,"iterations":2,"talus_ticks":4},
        {"type":"select_tiles","save_as":"road","area":{"x":5183,"y":5184,"width":2,"height":1}},
        {"type":"paint_underlay","selection":"road","value":0},
        {"type":"paint_overlay","selection":"road","value":0},
        {"type":"set_shape","selection":"road","value":5},
        {"type":"rotate_surface","selection":"road","value":3},
        {"type":"place","definition":0,"anchor":[5186,5188,0]},
        {"type":"place","definition":0,"anchor":[5187,5188,0]},
        {"type":"select_locations","save_as":"trees","area":{"x":5186,"y":5188,"width":2,"height":1}},
        {"type":"group","selection":"trees","origin":[5186,5188,0],"group":"trees"},
        {"type":"rotate","selection":"trees","origin":[5186,5188,0],"turns":1},
        {"type":"duplicate","selection":"trees","origin":[5186,5188,0],"destination":[5180,5188,0]}
      ]
    })");
    const auto canonical = CommandWriter{}.write(recipe);
    const auto reparsed = CommandReader{}.read(canonical);
    CHECK(CommandWriter{}.write(reparsed) == canonical);
    CommandExecutor{}.execute(session, reparsed, &floors);
    REQUIRE(session.validate().valid());
    REQUIRE(session.drafts().size() == 2);
    CHECK(session.selectionCounts().at("join").samples == 4);
    CHECK(session.selectionCounts().at("trees").placements == 2);
    REQUIRE(session.groups().size() == 2);
    const auto expected = session.sourceRegion(NE);
    const auto expectedWest = session.sourceRegion(NW);
    CHECK(expected.tile(0, {0, 0}).underlay == 1);
    CHECK(expected.tile(0, {0, 0}).overlay == 1);
    CHECK(expected.tile(0, {0, 0}).rotation == 3);
    const auto preview = session.preview();
    CHECK(preview.region(NW)->cornerHeights({5183, 5184, 0}).southeast ==
          preview.region(NE)->cornerHeights({5184, 5184, 0}).southwest);

    session.undo(preview, {}, {});
    CHECK(session.drafts().empty());
    CHECK(session.groups().empty());
    CHECK(session.selectionCounts().empty());
    session.redo(preview, {}, {});
    CHECK(session.sourceRegion(NE) == expected);
    CHECK(session.sourceRegion(NW) == expectedWest);
    CHECK(fixture.maps.read(NE) == baseline);
    CHECK(fixture.maps.read(NW) == westBefore);

    auto invalid = CommandSequence{recipe.target, {}};
    invalid.commands.emplace_back(WorldCommand{EditSurface{SurfaceOperation::SetFlags, WorldArea{5184, 5184, 1, 1, 0}, 1}});
    invalid.commands.emplace_back(WorldCommand{EditSurface{SurfaceOperation::SetShape, WorldArea{5184, 5184, 1, 1, 0}, 12}});
    CHECK_THROWS_AS(session.execute(invalid, &floors), ForgeError);
    CHECK(session.sourceRegion(NE) == expected);
    CHECK(session.groups().size() == 2);

    REQUIRE(std::ofstream(fixture.fixture.directory / "base" / ".asset-pipeline-copy"));
    REQUIRE(session.commit(fixture.maps) == std::vector<eld::assets::region::RegionId>{NW, NE});
    CHECK(session.drafts().empty());
    const eld::assets::region::RegionStore cold(fixture.cache);
    CHECK(*cold.read(NE) == expected);
    CHECK(*cold.read(NW) == expectedWest);
    CHECK(*baseline != expected);
    CHECK(*westBefore != expectedWest);
    const auto scene = eld::world::RegionLoader(cold, fixture.locations).load(*cold.read(NE));
    CHECK(scene.collision == preview.region(NE)->collision);
}

TEST_CASE("World recipes explicitly create and copy regions and reject invalid sequences", "[world-forge]")
{
    const Session fixture;
    constexpr std::uint16_t First = 0x5251;
    constexpr std::uint16_t Second = 0x5351;
    WorldSession session(fixture.maps, fixture.locations);
    const CommandSequence recipe{WorldTarget{{First, Second}},
        {WorldCommand{CreateRegion{First}}, WorldCommand{CopyRegion{First, Second}}}};
    session.execute(CommandReader{}.read(CommandWriter{}.write(recipe)));
    const auto first = session.sourceRegion(First);
    const auto second = session.sourceRegion(Second);
    CHECK(first.tiles == second.tiles);
    REQUIRE(session.drafts().size() == 2);
    session.revert();
    CHECK(session.drafts().empty());
    CHECK_FALSE(fixture.maps.find(First));

    auto invalid = recipe;
    invalid.commands.emplace_back(WorldCommand{CreateRegion{Second}});
    CHECK_THROWS_AS(session.execute(invalid), ForgeError);
    CHECK(session.drafts().empty());
    CHECK_FALSE(session.canUndo());
}

TEST_CASE("World publication checks authored definition dependencies and supports explicit placement identities", "[world-forge]")
{
    Session fixture;
    REQUIRE(std::ofstream(fixture.fixture.directory / "base" / ".asset-pipeline-copy"));
    eld::floor::FloorStore floors(fixture.cache);
    const WorldTarget target{{NE}};
    WorldSession session(fixture.cache, fixture.maps, fixture.locations);
    session.open(target);
    const auto historicalPlacement = session.placementAt(NE, 0);
    REQUIRE(historicalPlacement);
    const auto id = static_cast<std::uint64_t>(historicalPlacement->id);
    SelectWorld select{WorldSelectionKind::Locations, "one"};
    select.placementIds = {id};
    const CommandSequence recipe{target, {
        WorldCommand{std::move(select)},
        WorldCommand{EditPlacements{PlacementOperation::Remove, "one"}},
        WorldCommand{EditSurface{SurfaceOperation::PaintUnderlay, WorldArea{5185, 5185, 1, 1, 0}, 0}}
    }};
    session.execute(CommandReader{}.read(CommandWriter{}.write(recipe)), &floors);
    CHECK_FALSE(session.find(historicalPlacement->id));
    CHECK(session.sourceRegion(NE).tile(0, {1, 1}).underlay == 1);

    auto other = *floors.read(0);
    other.name = "Another floor";
    floors.update(0, other);
    const auto before = readTerrainPayload(fixture.cache, NE);
    REQUIRE_THROWS_AS(session.commit(fixture.maps), ForgeError);
    CHECK(readTerrainPayload(fixture.cache, NE) == before);
    CHECK(session.dirty());
    CHECK(fixture.maps.read(NE)->locations.size() == 1);
}

TEST_CASE("World import and copy reject new missing definitions without changing the source",
          "[world-forge]")
{
    Session fixture;
    const auto root = fixture.fixture.directory / "base";
    REQUIRE(std::ofstream(root / ".asset-pipeline-copy"));
    eld::floor::FloorStore floors(fixture.cache);
    const auto valid = fixture.maps.read(NE);
    auto historical = *valid;
    historical.tile(0, {0, 0}).underlay = 174;
    fixture.maps.update(NE, historical, valid);

    constexpr std::uint16_t Destination = 0x5351;
    WorldSession session(fixture.cache, fixture.maps, fixture.locations);
    const WorldTarget target{{NE, Destination}};
    const auto contents = [](const fs::path& file) {
        std::ifstream input(file, std::ios::binary);
        REQUIRE(input);
        return std::string(std::istreambuf_iterator<char>(input), {});
    };
    const auto snapshot = [&] {
        std::array<std::string, 6> files;
        files[0] = contents(root / "main_file_cache.dat");
        for (std::size_t index = 0; index < 5; ++index) {
            files[index + 1] = contents(root / ("main_file_cache.idx" + std::to_string(index)));
        }
        return files;
    };
    const auto before = snapshot();
    CHECK_THROWS_AS(session.execute({target, {WorldCommand{CopyRegion{NE, Destination}}}}, &floors), ForgeError);
    CHECK(!session.canUndo());
    CHECK(snapshot() == before);
    CHECK(fixture.maps.read(NE)->tile(0, {0, 0}).underlay == 174);

    auto imported = *valid;
    REQUIRE(!imported.locations.empty());
    imported.locations.front().definitionId = 9000;
    const auto payloads = eld::assets::region::RegionEncoder{}.encode(imported);
    const auto terrain = fixture.fixture.directory / "missing-def.terrain";
    const auto locations = fixture.fixture.directory / "missing-def.locations";
    const auto write = [](const auto& path, const auto& bytes) {
        std::ofstream output(path, std::ios::binary);
        output.write(reinterpret_cast<const char*>(bytes.data()), bytes.size());
        REQUIRE(output);
    };
    write(terrain, payloads.terrain);
    write(locations, payloads.locations);
    CHECK_THROWS_AS(session.execute({target, {WorldCommand{ImportRegion{Destination, terrain, locations}}}}, &floors),
                    ForgeError);
    CHECK(!session.canUndo());
    CHECK(snapshot() == before);
    CHECK_FALSE(fixture.maps.find(Destination));
}

TEST_CASE("Every world command has a stable versioned recipe representation", "[world-forge]")
{
    using enum SurfaceOperation;
    const WorldArea area{5184, 5184, 2, 2, 0};
    const TerrainLayerPosition anchor{5184, 5184, 0};
    const WorldTarget target{{NE, SE}};
    CommandSequence recipe{target, {}};
    const auto add = [&](WorldCommand item) { recipe.commands.emplace_back(std::move(item)); };
    for (const auto selection : {WorldSelectionKind::Tiles, WorldSelectionKind::Corners,
                                 WorldSelectionKind::Locations, WorldSelectionKind::Area, WorldSelectionKind::Region}) {
        add(SelectWorld{selection, "sample", area, NE});
    }
    for (const auto operation : {TerrainBrushOperation::Raise, TerrainBrushOperation::Lower,
                                 TerrainBrushOperation::Flatten, TerrainBrushOperation::Smooth,
                                 TerrainBrushOperation::Noise, TerrainBrushOperation::Erode, TerrainBrushOperation::SetHeight}) {
        add(EditElevation{operation, area, 1, 67, TerrainDab{5184, 5184}, .75, TerrainFalloff::Smooth, 5, 2, 3});
    }
    for (const auto operation : {PaintUnderlay, PaintOverlay, ClearSurface, SetShape, RotateSurface, SetFlags}) {
        add(EditSurface{operation, area, 1});
    }
    for (const auto operation : {PlacementOperation::Remove, PlacementOperation::Move, PlacementOperation::Rotate,
                                 PlacementOperation::Duplicate, PlacementOperation::Group, PlacementOperation::Ungroup}) {
        add(EditPlacements{operation, "sample", anchor, anchor, 2, "named"});
    }
    add(ScatterLocations{area, {1}, 123, 2, 1});
    add(CopyPlane{NE, 0, 1});
    add(CreateRegion{NE});
    add(CopyRegion{NE, SE});
    add(ImportRegion{SE, "terrain.bin", "locations.bin"});
    const auto canonical = CommandWriter{}.write(recipe);
    CHECK(CommandWriter{}.write(CommandReader{}.read(canonical)) == canonical);
    CHECK_THROWS_AS(CommandReader{}.read(R"({
      "format":"eldoria.forge","version":1,"target":{"type":"world","regions":[65536]},"commands":[]
    })"), ForgeError);
    CHECK_THROWS_AS(CommandReader{}.read(R"({
      "format":"eldoria.forge","version":1,"target":{"type":"world","regions":[]},
      "commands":[{"type":"raise","eval":"unsupported"}]
    })"), ForgeError);
}

TEST_CASE("Consecutive sculpt commands preserve exact undo and redo history",
          "[world-forge][sculpt-history]")
{
    Session fixture;
    WorldSession session(fixture.maps, fixture.locations);
    const WorldTarget target{{NE}};

    session.open(target);
    auto world = session.preview();

    const auto baseline = session.sourceRegion(NE);

    TerrainBrush brush;
    brush.operation = TerrainBrushOperation::Raise;
    brush.radius = .25;
    brush.strength = .125;

    std::vector<Region> snapshots{baseline};

    for (int i = 0; i < 3; ++i) {
        const CommandSequence recipe{
            target,
            {WorldCommand{SculptTerrain{
                0, brush, {{5196, 5196}}
            }}}
        };

        const auto canonical = CommandWriter{}.write(recipe);
        const auto parsed = CommandReader{}.read(canonical);

        CHECK(CommandWriter{}.write(parsed) == canonical);

        session.execute(parsed, world);
        snapshots.push_back(session.sourceRegion(NE));

        CHECK(snapshots.back() != snapshots[snapshots.size() - 2]);
    }

    const auto publish = [&](AuthoringRegionUpdate update) {
        for (auto& region : update.regions) {
            world.insertRegion(std::move(region));
        }
    };

    for (int i = 2; i >= 0; --i) {
        REQUIRE(session.canUndo());
        session.undo(world, {}, publish);
        CHECK(session.sourceRegion(NE) == snapshots[i]);
        world = session.preview();
    }

    CHECK_FALSE(session.canUndo());

    for (int i = 1; i <= 3; ++i) {
        REQUIRE(session.canRedo());
        session.redo(world, {}, publish);
        CHECK(session.sourceRegion(NE) == snapshots[i]);
        world = session.preview();
    }

    CHECK_FALSE(session.canRedo());
}

TEST_CASE("Constrained sculpting preserves occupied upper floors",
          "[world-forge][sculpt-constraints]")
{
    Session fixture;

    auto raise = stroke(
        TerrainBrushOperation::Raise,
        BridgeBed.x, BridgeBed.y, 100);

    const auto strict = fixture.authoring->preview(
        raise, fixture.world, {}, {});

    REQUIRE(error(strict));

    raise.brush.constrainHeight = true;

    const auto constrained = fixture.authoring->preview(
        raise, fixture.world, {}, {});

    REQUIRE_FALSE(error(constrained));

    fixture.apply(constrained.edit);

    CHECK(height(*fixture.authoring->terrain(NE),
                 BridgeBed.x, BridgeBed.y, 1) == 152);

    CHECK(height(*fixture.authoring->terrain(NE),
                 BridgeBed.x, BridgeBed.y, 0) <= 152);

    CHECK_NOTHROW(fixture.nativePayloads());

    fixture.apply(reversed(constrained.edit));

    CHECK(fixture.nativePayloads().empty());
}

TEST_CASE("Constrained sculpting saturates at native ground limits",
          "[world-forge][sculpt-constraints]")
{
    Session fixture;

    auto raise = stroke(
        TerrainBrushOperation::Raise, 5196, 5196, 100);

    raise.brush.constrainHeight = true;

    const auto upper = fixture.authoring->preview(
        raise, fixture.world, {}, {});

    REQUIRE_FALSE(error(upper));
    fixture.apply(upper.edit);

    CHECK(height(*fixture.authoring->terrain(NE),
                 5196, 5196) == 255);

    auto lower = raise;
    lower.brush.operation = TerrainBrushOperation::Lower;

    const auto bottom = fixture.authoring->preview(
        lower, fixture.world, {}, {});

    REQUIRE_FALSE(error(bottom));
    fixture.apply(bottom.edit);

    CHECK(height(*fixture.authoring->terrain(NE),
                 5196, 5196) == 0);

    CHECK_NOTHROW(fixture.nativePayloads());
}

TEST_CASE("Native and remote sculpt commands share a durable world draft", "[world-forge][shared-authoring]") {
    Session fixture;
    using Json = nlohmann::json;
    const eld::forge::LiveServiceOptions options{
        fixture.fixture.directory / "base", fixture.fixture.directory / "live",
        fixture.fixture.directory / "socket", "editor", {}};
    std::string editor, agent;
    const WorldTarget target{{NE}};
    TerrainBrush brush;
    brush.radius = .25;
    brush.strength = .125;
    brush.constrainHeight = true;
    const CommandSequence sequence{target, {WorldCommand{SculptTerrain{0, brush, {{5196,5196}}}}}};
    const auto commands = Json::parse(CommandWriter{}.write(sequence)).at("commands");
    Region expected;
    {
        eld::forge::live::Workspace workspace(options);
        editor = workspace.run({{"op","join"},{"agent","editor"}}).at("session").get<std::string>();
        agent = workspace.run({{"op","join"},{"agent","agent"}}).at("session").get<std::string>();
        const auto opened = workspace.run({
            {"op","open"},{"session",editor},{"id","open-1"},
            {"draft","world"},{"shared",true},
            {"target",{{"type","world"},{"regions",Json::array({NE})}}}
        });
        INFO(opened.dump(2));
        REQUIRE(opened.at("ok") == true);
        const auto first = workspace.applyWorld(editor,"world",0,"native-1",sequence);
        REQUIRE(first.at("ok") == true);
        CHECK(first.at("revision") == 1);
        CHECK(workspace.applyWorld(editor,"world",0,"native-1",sequence) == first);
        CHECK(workspace.applyWorld(editor,"world",0,"stale-1",sequence).at("category") == "conflict");
        const auto remote = workspace.run({{"op","apply"},{"session",agent},{"id","remote-1"},
            {"draft","world"},{"revision",std::uint64_t{1}},{"commands",commands}});
        INFO(remote.dump(2));
        REQUIRE(remote.at("ok") == true);
        CHECK(remote.at("revision") == 2);
        expected = workspace.worldInspection("world").session().sourceRegion(NE);
        CHECK(height(expected,5196,5196) == 36);
        CHECK(height(*fixture.maps.read(NE),5196,5196) == 32);
    }
    {
        eld::forge::live::Workspace recovered(options);
        CHECK(recovered.status().at("drafts").at("world").at("revision") == 2);
        CHECK(recovered.worldInspection("world").session().sourceRegion(NE) == expected);
        CHECK(recovered.applyWorld(editor,"world",0,"native-1",sequence).at("revision") == 1);
    }
}


TEST_CASE("Embedded Forge shares native edits with persistent socket clients", "[world-forge][embedded-authoring]") {
    Session fixture;
    using Json = nlohmann::json;
    const LiveServiceOptions options{fixture.fixture.directory / "base",
        fixture.fixture.directory / "live", fixture.fixture.directory / "socket", "editor", {}};
    LiveServiceHost host(options);
    std::jthread worker([&](std::stop_token token) { host.run(token); });
    LiveConnection connection(options.socket, std::chrono::seconds(5));
    std::string editor;
    host.access([&](live::Workspace& workspace) {
        editor = workspace.run({{"op","join"},{"agent","editor"}}).at("session").get<std::string>();
        const auto opened = workspace.run({{"op","open"},{"session",editor},{"id","open-1"},
            {"draft","world"},{"shared",true},{"target",{{"type","world"},{"regions",Json::array({NE})}}}});
        INFO(opened.dump());
        REQUIRE(opened.at("ok") == true);
    });
    const auto agent = connection.request({{"op","join"},{"agent","agent"}}).document.at("session").get<std::string>();
    TerrainBrush brush;
    brush.radius = .25;
    brush.strength = .125;
    brush.constrainHeight = true;
    const CommandSequence sequence{WorldTarget{{NE}}, {WorldCommand{SculptTerrain{0,brush,{{5196,5196}}}}}};
    host.access([&](live::Workspace& workspace) {
        const auto first = workspace.applyWorld(editor,"world",0,"native-1",sequence);
        INFO(first.dump());
        REQUIRE(first.at("ok") == true);
    });
    const auto commands = Json::parse(CommandWriter{}.write(sequence)).at("commands");
    const auto remote = connection.request({{"op","apply"},{"session",agent},{"id","remote-1"},
        {"draft","world"},{"revision",1},{"commands",commands}}).document;
    INFO(remote.dump());
    REQUIRE(remote.at("ok") == true);
    CHECK(remote.at("revision") == 2);
    host.access([&](live::Workspace& workspace) {
        CHECK(height(workspace.worldInspection("world").session().sourceRegion(NE),5196,5196) == 36);
    });
    CHECK(connection.request({{"op","status"}}).document.at("drafts").at("world").at("revision") == 2);
    worker.request_stop();
    worker.join();
    CHECK(height(*fixture.maps.read(NE),5196,5196) == 32);
}


TEST_CASE("Shared history enforces transaction ownership",
          "[world-forge][shared-permissions]") {
    Session fixture;
    using Json = nlohmann::json;

    const eld::forge::LiveServiceOptions options{
        fixture.fixture.directory / "base",
        fixture.fixture.directory / "permissions-live",
        fixture.fixture.directory / "permissions-socket",
        "editor", {}};

    const WorldTarget target{{NE}};
    TerrainBrush brush;
    brush.radius = .25;
    brush.strength = .125;
    brush.constrainHeight = true;

    const CommandSequence sequence{
        target,
        {WorldCommand{SculptTerrain{
            0, brush, {{5196,5196}}
        }}}
    };

    std::string editor, agent;

    {
        eld::forge::live::Workspace workspace(options);

        editor = workspace.run({
            {"op","join"},{"agent","editor"}
        }).at("session").get<std::string>();

        agent = workspace.run({
            {"op","join"},{"agent","agent"}
        }).at("session").get<std::string>();

        REQUIRE(workspace.run({
            {"op","open"},
            {"session",editor},
            {"id","open"},
            {"draft","world"},
            {"shared",true},
            {"target",{
                {"type","world"},
                {"regions",Json::array({NE})}
            }}
        }).at("ok") == true);

        REQUIRE(workspace.applyWorld(
            editor,"world",0,"human-edit",sequence
        ).at("ok") == true);

        REQUIRE(workspace.applyWorld(
            agent,"world",1,"agent-edit",sequence
        ).at("ok") == true);

        auto request = [&](const std::string& session,
                           const std::string& op,
                           std::uint64_t revision,
                           const std::string& id,
                           const std::string& policy = "") {
            Json input{
                {"op",op},
                {"session",session},
                {"draft","world"},
                {"revision",revision},
                {"id",id}
            };
            if (!policy.empty()) input["policy"] = policy;
            return workspace.run(input);
        };

        // Personal mode protects the agent's transaction.
        CHECK(request(editor,"undo",2,"denied-human")
            .at("ok") == false);

        // Agent cannot change permissions.
        CHECK(request(agent,"history_policy",2,
            "denied-policy","collaborative")
            .at("ok") == false);

        // Agent can undo its own transaction.
        REQUIRE(request(agent,"undo",2,"agent-undo")
            .at("ok") == true);

        CHECK(height(workspace.worldInspection("world")
            .session().sourceRegion(NE),5196,5196) == 34);

        // Agent cannot undo the preceding human edit.
        CHECK(request(agent,"undo",3,"denied-agent")
            .at("ok") == false);

        REQUIRE(request(agent,"redo",3,"agent-redo")
            .at("ok") == true);

        CHECK(height(workspace.worldInspection("world")
            .session().sourceRegion(NE),5196,5196) == 36);

        // Owner enables collaborative history.
        REQUIRE(request(editor,"history_policy",4,
            "enable-collaboration","collaborative")
            .at("ok") == true);

        REQUIRE(request(editor,"undo",5,"global-undo")
            .at("ok") == true);

        // Owner restricts history access.
        REQUIRE(request(editor,"history_policy",6,
            "restrict-history","owner_only")
            .at("ok") == true);

        CHECK(request(agent,"redo",7,"denied-redo")
            .at("ok") == false);

        REQUIRE(request(editor,"redo",7,"owner-redo")
            .at("ok") == true);

        const auto status =
            workspace.status().at("drafts").at("world");

        CHECK(status.at("revision") == 8);
        CHECK(status.at("history_policy") == "owner_only");
        CHECK(status.at("transaction_authors") ==
            Json::array({"editor","agent"}));
    }

    // Recover ownership, permissions and geometry from journal.
    {
        eld::forge::live::Workspace recovered(options);

        const auto status =
            recovered.status().at("drafts").at("world");

        CHECK(status.at("revision") == 8);
        CHECK(status.at("history_policy") == "owner_only");
        CHECK(status.at("history_cursor") == 2);
        REQUIRE(recovered.run({{"op","reserve_region"},{"session",editor},
            {"draft","world"},{"id","reserve-test"},{"revision",std::uint64_t{8}},
            {"region",NE},{"assignee","editor"}}).at("ok") == true);
        REQUIRE(recovered.run({{"op","reservations"},{"session",editor},
            {"draft","world"},{"id","enable-test"},{"revision",std::uint64_t{9}},
            {"enabled",true}}).at("ok") == true);
        CHECK(recovered.applyWorld(agent,"world",10,"blocked-edit",sequence).at("ok") == false);
        CHECK(recovered.status().at("drafts").at("world").at("revision") == 10);
        CHECK(status.at("transaction_authors") ==
            Json::array({"editor","agent"}));

        CHECK(height(recovered.worldInspection("world")
            .session().sourceRegion(NE),5196,5196) == 36);

        CHECK(height(*fixture.maps.read(NE),5196,5196) == 32);
    }
}


TEST_CASE("Reserved regions permit independent sculpting",
          "[world-forge][region-reservations]") {
    Session fixture;
    using Json = nlohmann::json;

    const eld::forge::LiveServiceOptions options{
        fixture.fixture.directory / "base",
        fixture.fixture.directory / "reservation-live",
        fixture.fixture.directory / "reservation-socket",
        "editor", {}};

    eld::forge::live::Workspace workspace(options);

    const auto join = [&](const char* name) {
        return workspace.run({
            {"op","join"},{"agent",name}
        }).at("session").get<std::string>();
    };

    const auto editor = join("editor");
    const auto first = join("agent-one");
    const auto second = join("agent-two");

    const auto west = static_cast<std::uint16_t>(NE - 256);

    REQUIRE(workspace.run({
        {"op","open"},
        {"session",editor},
        {"id","open"},
        {"draft","world"},
        {"shared",true},
        {"target",{
            {"type","world"},
            {"regions",Json::array({NE,west})}
        }}
    }).at("ok") == true);

    const auto request = [&](Json input) {
        input["session"] = editor;
        input["draft"] = "world";
        input["revision"] =
            workspace.worldRevision()->revision;
        return workspace.run(input);
    };

    REQUIRE(request({
        {"op","reserve_region"},
        {"id","reserve-east"},
        {"region",NE},
        {"assignee","agent-one"}
    }).at("ok") == true);

    REQUIRE(request({
        {"op","reserve_region"},
        {"id","reserve-west"},
        {"region",west},
        {"assignee","agent-two"}
    }).at("ok") == true);

    REQUIRE(request({
        {"op","reservations"},
        {"id","enable"},
        {"enabled",true}
    }).at("ok") == true);

    TerrainBrush brush;
    brush.radius = .25;
    brush.strength = .125;
    brush.constrainHeight = true;

    const auto sculpt = [&](const std::string& actor,
                            const char* id,
                            double x, double y) {
        const CommandSequence sequence{
            workspace.worldInspection("world")
                .session().target(),
            {WorldCommand{SculptTerrain{
                0,brush,{{x,y}}
            }}}
        };

        return workspace.applyWorld(
            actor,"world",
            workspace.worldRevision()->revision,
            id,sequence);
    };

    const auto before = workspace.worldRevision()->revision;

    CHECK(sculpt(second,"denied-east",5196,5196)
        .at("ok") == false);

    CHECK(workspace.worldRevision()->revision == before);

    REQUIRE(sculpt(first,"allowed-east",5196,5196)
        .at("ok") == true);

    const double westX = (west >> 8) * 64 + 32;
    const double westY = (west & 255) * 64 + 32;

    REQUIRE(sculpt(second,"allowed-west",westX,westY)
        .at("ok") == true);

    CHECK(sculpt(first,"denied-west",westX,westY)
        .at("ok") == false);

    CHECK(workspace.worldRevision()->revision == before + 2);
}
