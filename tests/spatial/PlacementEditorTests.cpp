#include <catch2/catch_test_macros.hpp>

#include "RegionCodecFixture.h"

#include <cstdlib>
#include <filesystem>
#include <fstream>

#include "archive/ArchiveHashes.h"
#include "binary/ByteWriter.h"
#include "cache/Cache.h"
#include "world/region/WorldRevisions.h"
#include "world/region/RegionLoader.h"
#include "TerrainStrokeGesture.h"

namespace {
namespace fs = std::filesystem;
using eld::binary::ByteWriter;
using eld::binary::CompressionType;
using namespace eld::forge;
using eld::world::TilePosition;
using eld::world::World;

constexpr std::uint16_t West = 20560;
constexpr std::uint16_t East = 20816;
constexpr int Seam = 5184;
constexpr int Y = 5140;

class Fixture {
public:
    Fixture()
    {
        auto pattern = (fs::temp_directory_path() / "eldoria-placement-test-XXXXXX").string();
        const char* created = ::mkdtemp(pattern.data());
        REQUIRE(created);
        root = created;
        fs::create_directory(root / "base");
        for (const auto* file : {"dat", "idx0", "idx1", "idx2", "idx3", "idx4"}) {
            std::ofstream output(root / "base" / (std::string("main_file_cache.") + file), std::ios::binary);
            REQUIRE(output);
        }
        const eld::cache::Cache cache(root / "base");
        auto config = cache.open(eld::cache::IndexId::Config);
        auto maps = cache.open(eld::cache::IndexId::Maps);
        for (int i = 0; i < 5; ++i) {
            if (i == 2) {
                config.create({archive({{"loc.dat", {0, 2, 14, 2, 15, 1, 0, 14, 3, 15, 4, 0}},
                                        {"loc.idx", {0, 2, 0, 5, 0, 5}}}), CompressionType::None});
            } else {
                config.create({{0}, CompressionType::None});
            }
        }
        const std::vector<std::uint8_t> terrain(4 * 64 * 64, 0);
        ByteWriter index;
        const auto makeRegion = [&](std::uint16_t region, const std::vector<eld::assets::region::Region::Location>& records) {
            index.writeU16(region);
            index.writeU16(maps.create({terrain, CompressionType::Gzip}));
            index.writeU16(maps.create({region_fixture::encodeLocations(records), CompressionType::Gzip}));
            index.writeU8(0);
        };
        const eld::assets::region::Region::Location spawn{0, 0, {63, 20}, 10, 0};
        makeRegion(West, {spawn, spawn});
        makeRegion(East, {});
        config.create({archive({{"map_index", index.data()}, {"map_version", std::vector<std::uint8_t>(8)},
                                {"map_crc", std::vector<std::uint8_t>(16)}}), CompressionType::None});
    }

    ~Fixture()
    {
        std::error_code ignored;
        fs::remove_all(root, ignored);
    }

    fs::path root;

private:
    static std::vector<std::uint8_t> archive(
        std::initializer_list<std::pair<std::string_view, std::vector<std::uint8_t>>> files)
    {
        ByteWriter table;
        ByteWriter contents;
        table.writeU16(files.size());
        for (const auto& [name, bytes] : files) {
            table.writeU32(eld::archive::hashName(name));
            table.writeU24(bytes.size());
            table.writeU24(bytes.size());
            contents.writeBytes(bytes);
        }
        ByteWriter result;
        result.writeU24(table.size() + contents.size());
        result.writeU24(table.size() + contents.size());
        result.writeBytes(table.data());
        result.writeBytes(contents.data());
        return result.takeData();
    }
};

} // namespace

TEST_CASE("Placed Locations retain shared definitions with independent placement state", "[shared-definitions]")
{
    const Fixture fixture;
    const eld::cache::Cache cache(fixture.root / "base");
    const eld::assets::region::RegionStore maps(cache);
    std::weak_ptr<const eld::location::LocationDefinition> definition;
    {
        World world;
        {
            const eld::location::LocationStore definitions(cache);
            definition = definitions.read(0);
            auto data = *maps.read(West);
            data.locations[1].position.y += 1;
            data.locations[1].rotation = 1;
            world.insertRegion(eld::world::RegionLoader(maps, definitions).load(data));
        }
        REQUIRE_FALSE(definition.expired());
        const auto* region = world.region(West);
        REQUIRE(region);
        const auto& first = region->location(0);
        const auto& second = region->location(1);
        CHECK(first.definition == definition.lock());
        CHECK(second.definition == first.definition);
        CHECK(first.tile != second.tile);
        CHECK(first.ordinal != second.ordinal);
        CHECK(first.rotation != second.rotation);
        CHECK(first.footprintWidth == 2);
        CHECK(second.footprintWidth == 1);
    }
    CHECK(definition.expired());
}

TEST_CASE("RegionLoader anchors each native placement once and preserves its ordinal", "[world-region]")
{
    const Fixture fixture;
    const eld::cache::Cache cache(fixture.root / "base");
    const eld::assets::region::RegionStore maps(cache);
    const eld::location::LocationStore definitions(cache);
    const eld::world::RegionLoader loader(maps, definitions);
    auto data = *maps.read(West);
    data.locations.push_back({1, 2, {10, 15}, 10, 1});
    const auto region = loader.load(data);

    REQUIRE(region.locations().size() == 3);
    const auto& seam = region.plane(0).terrain().tile({63, 20});
    REQUIRE(seam.locations.size() == 2);
    CHECK(&region.location(0) == &seam.locations[0]);
    CHECK(&region.location(1) == &seam.locations[1]);
    CHECK(region.location(0).ordinal == 0);
    CHECK(region.location(1).ordinal == 1);

    const auto& terrain = region.plane(2).terrain();
    const auto& anchor = terrain.tile({10, 15});
    REQUIRE(anchor.locations.size() == 1);
    const auto& location = anchor.locations.front();
    CHECK(&region.location(2) == &location);
    CHECK(location.ordinal == 2);
    CHECK(location.sourcePlane == 2);
    CHECK(location.id == 1);
    CHECK(location.footprintWidth == 4);
    CHECK(location.footprintLength == 3);
    CHECK(terrain.tile({13, 17}).locations.empty());
    CHECK(region.collision.blocked({region.origin().x + 13, region.origin().y + 17, 2}));

    World world;
    world.insertRegion(loader.load(*maps.read(East)));
    CHECK(world.region(East)->locations().empty());
    CHECK(world.region(East)->collision.blocked({Seam, Y, 0}));
    world.insertRegion(region);
    CHECK_FALSE(world.canMove({Seam - 1, Y, 0}, {Seam, Y, 0}));
    CHECK(world.canMove({Seam - 1, Y + 1, 0}, {Seam, Y + 1, 0}));
    CHECK(&world.region(West)->location(2) == &world.region(West)->plane(2).terrain().tile({10, 15}).locations.front());
}

TEST_CASE("Native scenery encoding retains duplicate spawns and rejects unrepresentable records")
{
    const std::vector<eld::assets::region::Region::Location> spawns{{4, 1, {63, 0}, 2, 3}, {4, 1, {63, 0}, 2, 3},
                                         {130, 3, {63, 63}, 22, 2}};
    CHECK(region_fixture::decodeLocations(region_fixture::encodeLocations(spawns)) == spawns);
    CHECK(region_fixture::encodeLocations({}) == std::vector<std::uint8_t>{0});
    CHECK_THROWS(region_fixture::encodeLocations({spawns.back(), spawns.front()}));
    CHECK_THROWS(region_fixture::encodeLocations({{40000, 0, {0, 0}, 10, 0}}));
}

TEST_CASE("Editor seam collision matches cold loads and undo preserves overlapping blockers and identities")
{
    const Fixture fixture;
    const eld::cache::Cache cache(fixture.root / "base");
    const eld::assets::region::RegionStore maps(cache);
    const eld::location::LocationStore definitions(cache);
    REQUIRE(definitions.read(1)->width == 3);
    REQUIRE(definitions.read(1)->length == 4);
    REQUIRE(definitions.read(0)->width == 2);
    const eld::world::RegionLoader loader(maps, definitions);
    World world;
    world.insertRegion(loader.load(*maps.read(West)));
    world.insertRegion(loader.load(*maps.read(East)));
    const TilePosition spill{Seam, Y, 0};
    REQUIRE(world.region(East)->collision.blocked(spill));
    CHECK_FALSE(world.canMove({Seam, Y + 1, 0}, spill));

    WorldSession editor(maps, definitions);
    const auto first = *editor.placementAt(West, 0);
    const auto second = *editor.placementAt(West, 1);
    REQUIRE(first.id != second.id);
    const auto publish = [&](PlacementUpdate update) {
        for (auto& region : update.regions) {
            world.insertRegion(std::move(region));
        }
    };
    editor.apply({first, std::nullopt}, world, {}, publish);
    CHECK(world.region(East)->collision.blocked(spill));
    editor.undo(world, {}, publish);
    REQUIRE(editor.placementAt(West, 0) == first);
    REQUIRE(editor.placementAt(West, 1) == second);
    editor.redo(world, {}, publish);
    const auto moved = WorldSession::at(second, {Seam + 2, Y, 0});
    editor.apply({second, moved}, world, {}, publish);
    CHECK_FALSE(world.region(East)->collision.blocked(spill));
    CHECK(world.region(East)->collision.blocked({Seam + 3, Y, 0}));
    CHECK(editor.find(second.id) == moved);
    const std::array protectedTiles{spill};
    CHECK_THROWS(editor.undo(world, protectedTiles, publish));
    CHECK(editor.find(second.id) == moved);
    editor.undo(world, {}, publish);
    CHECK(world.region(East)->collision.blocked(spill));
    CHECK(editor.find(second.id) == second);
    editor.redo(world, {}, publish);
    CHECK(editor.find(second.id) == moved);

    auto workspace = WorldRevisions(fixture.root / "workspace", fixture.root / "base");
    auto stale = WorldRevisions(fixture.root / "workspace", fixture.root / "base");
    const auto revision = workspace.save(editor, world, {Seam, Y + 1, 0});
    CHECK_THROWS(stale.save(editor, world, {Seam, Y + 1, 0}));
    fs::create_directory(fixture.root / "workspace" / ".save-interrupted");
    CHECK(WorldRevisions(fixture.root / "workspace", fixture.root / "base").revision() == revision);
    const WorldRevisions reopened(fixture.root / "workspace", fixture.root / "base", revision);
    const eld::cache::Cache saved(reopened.cache());
    const eld::assets::region::RegionStore savedMaps(saved);
    const eld::location::LocationStore savedDefinitions(saved);
    const WorldSession recovered(savedMaps, savedDefinitions, reopened.identities(), reopened.nextId());
    CHECK(recovered.find(second.id) == moved);
    CHECK_FALSE(recovered.find(first.id));
    CHECK(eld::world::RegionLoader(savedMaps, savedDefinitions).load(*savedMaps.read(East)).collision == world.region(East)->collision);
    CHECK(eld::world::RegionLoader(maps, definitions).load(*maps.read(East)).collision.blocked(spill));
    const auto later = workspace.save(editor, world, {Seam, Y + 1, 0});
    CHECK(later != revision);
    CHECK(fs::is_directory(reopened.cache()));
}

TEST_CASE("A building selection can move in one command and roll back as a unit")
{
    const Fixture fixture;
    const eld::cache::Cache cache(fixture.root / "base");
    const eld::assets::region::RegionStore maps(cache);
    const eld::location::LocationStore definitions(cache);
    const eld::world::RegionLoader loader(maps, definitions);
    World world;
    world.insertRegion(loader.load(*maps.read(West)));
    world.insertRegion(loader.load(*maps.read(East)));
    WorldSession editor(maps, definitions);
    const auto shell = *editor.placementAt(West, 0);
    const auto furnishing = *editor.placementAt(West, 1);
    const auto movedShell = WorldSession::at(shell, {Seam + 2, Y, 0});
    const auto movedFurnishing = WorldSession::at(furnishing, {Seam + 4, Y, 0});
    const std::vector<PlacementChange> changes{{shell, movedShell}, {furnishing, movedFurnishing}};
    unsigned publications = 0;
    const auto publish = [&](PlacementUpdate update) {
        ++publications;
        for (auto& region : update.regions) {
            world.insertRegion(std::move(region));
        }
    };
    const std::array protectedTiles{TilePosition{Seam + 5, Y, 0}};
    CHECK_THROWS(editor.applyTogether(changes, world, protectedTiles, publish));
    CHECK(publications == 0);
    CHECK(editor.find(shell.id) == shell);
    CHECK(editor.find(furnishing.id) == furnishing);
    editor.applyTogether(changes, world, {}, publish);
    CHECK(publications == 1);
    CHECK(editor.find(shell.id) == movedShell);
    CHECK(editor.find(furnishing.id) == movedFurnishing);
    editor.undo(world, {}, publish);
    CHECK(publications == 2);
    CHECK_FALSE(editor.canUndo());
    CHECK(editor.find(shell.id) == shell);
    CHECK(editor.find(furnishing.id) == furnishing);
}

TEST_CASE("Named placement groups rotate rectangular footprints across seams and reopen with their pivot")
{
    const Fixture fixture;
    const eld::cache::Cache cache(fixture.root / "base");
    const eld::assets::region::RegionStore maps(cache);
    const eld::location::LocationStore definitions(cache);
    const eld::world::RegionLoader loader(maps, definitions);
    World world;
    world.insertRegion(loader.load(*maps.read(West)));
    world.insertRegion(loader.load(*maps.read(East)));
    WorldSession editor(maps, definitions);
    const auto shell = *editor.placementAt(West, 0);
    const auto roof = *editor.placementAt(West, 1);
    const auto initialPivot = WorldSession::anchor(shell);
    const auto furniture = editor.create(1, 10, {Seam - 2, Y + 2, 1});
    const auto publish = [&](PlacementUpdate update) {
        for (auto& region : update.regions) {
            world.insertRegion(std::move(region));
        }
    };
    editor.apply({std::nullopt, furniture}, world, {}, publish);
    const auto cottage = editor.makeGroup("Test \"furnished cottage\"", initialPivot,
                                          {shell.id, roof.id, furniture.id});
    editor.applyEdit({{}, {{std::nullopt, cottage}}}, world, {}, publish);
    REQUIRE(editor.groupFor(shell.id)->pivot == initialPivot);
    CHECK(editor.groupFor(furniture.id)->members == cottage.members);

    const eld::world::TerrainLayerPosition target{Seam + 3, Y + 2, 0};
    const auto rotated = editor.transform(cottage.members, initialPivot, target, 1, false);
    REQUIRE(rotated.placements.size() == 3);
    CHECK(WorldSession::anchor(*rotated.placements[0].after) ==
          eld::world::TerrainLayerPosition{Seam + 3, Y + 1, 0});
    CHECK(WorldSession::anchor(*rotated.placements[2].after) ==
          eld::world::TerrainLayerPosition{Seam + 5, Y + 1, 1});
    CHECK(rotated.placements[2].after->spawn.rotation == 1);
    const std::array protectedTiles{TilePosition{Seam + 3, Y + 1, 0}};
    CHECK_THROWS(editor.applyEdit(rotated, world, protectedTiles, publish));
    CHECK(editor.find(shell.id) == shell);
    REQUIRE(editor.groupFor(shell.id)->pivot == initialPivot);
    editor.applyEdit(rotated, world, {}, publish);
    REQUIRE(editor.groupFor(shell.id)->pivot == target);
    CHECK(world.region(East)->collision.blocked(protectedTiles.front()));

    auto fullTurn = editor.transform(cottage.members, target, target, 4, false);
    CHECK(fullTurn.placements[0].after == editor.find(shell.id));
    const auto copies = editor.transform(cottage.members, target, {Seam + 7, Y + 10, 0}, -1, true);
    REQUIRE(copies.groups.size() == 1);
    const auto copied = *copies.groups.front().after;
    CHECK(copied.id != cottage.id);
    CHECK(copied.members[0] != shell.id);
    editor.applyEdit(copies, world, {}, publish);
    CHECK(editor.groups().size() == 2);

    PlacementEdit removal;
    for (const auto id : copied.members) {
        removal.placements.push_back({editor.find(id), std::nullopt});
    }
    editor.applyEdit(removal, world, {}, publish);
    CHECK(editor.groups().size() == 1);
    editor.undo(world, {}, publish);
    REQUIRE(editor.groupFor(copied.members[0]));
    CHECK(*editor.groupFor(copied.members[0]) == copied);
    editor.redo(world, {}, publish);
    CHECK_FALSE(editor.find(copied.members[0]));

    auto workspace = WorldRevisions(fixture.root / "workspace", fixture.root / "base");
    const auto revision = workspace.save(editor, world, {Seam + 1, Y + 1, 0});
    const WorldRevisions reopened(fixture.root / "workspace", fixture.root / "base", revision);
    const eld::cache::Cache saved(reopened.cache());
    const eld::assets::region::RegionStore savedMaps(saved);
    const eld::location::LocationStore savedDefinitions(saved);
    const WorldSession recovered(savedMaps, savedDefinitions, reopened.identities(), reopened.nextId(),
                                    reopened.groups(), reopened.nextGroupId());
    CHECK(recovered.groups() == editor.groups());
    CHECK(recovered.find(furniture.id) == editor.find(furniture.id));
    CHECK(reopened.nextGroupId() > static_cast<std::uint64_t>(copied.id));
    CHECK(eld::world::RegionLoader(savedMaps, savedDefinitions).load(*savedMaps.read(East)).collision == world.region(East)->collision);
}

TEST_CASE("Grouping metadata leaves native cache payloads valid for the accepted single-placement editor")
{
    const Fixture fixture;
    const eld::cache::Cache cache(fixture.root / "base");
    const eld::assets::region::RegionStore maps(cache);
    const eld::location::LocationStore definitions(cache);
    World world;
    world.insertRegion(eld::world::RegionLoader(maps, definitions).load(*maps.read(West)));
    WorldSession editor(maps, definitions);
    const auto first = *editor.placementAt(West, 0);
    const auto second = *editor.placementAt(West, 1);
    const auto group = editor.makeGroup("Same-tile scenery", WorldSession::anchor(first), {first.id, second.id});
    const auto publish = [](PlacementUpdate update) {
        REQUIRE(update.scenery.empty());
    };
    editor.applyEdit({{}, {{std::nullopt, group}}}, world, {}, publish);
    REQUIRE(editor.groupFor(first.id));
    CHECK(editor.changedRegions().empty());
    editor.undo(world, {}, publish);
    CHECK_FALSE(editor.groupFor(first.id));
    editor.redo(world, {}, publish);
    REQUIRE(editor.groupFor(second.id));
    CHECK(*editor.groupFor(second.id) == group);
    auto workspace = WorldRevisions(fixture.root / "workspace", fixture.root / "base");
    const auto revision = workspace.save(editor, world, {Seam - 2, Y, 0});
    const WorldRevisions reopened(fixture.root / "workspace", fixture.root / "base", revision);
    const eld::cache::Cache saved(reopened.cache());
    const eld::assets::region::RegionStore savedMaps(saved);
    CHECK(savedMaps.read(West)->locations == maps.read(West)->locations);
    CHECK(reopened.groups().at(group.id) == group);
}

TEST_CASE("Terrain stroke dabs keep fixed spacing across input subdivision and source gaps")
{
    TerrainBrush brush;
    brush.radius = 2;
    eld::elforge::TerrainStrokeGesture coarse, fine;
    coarse.begin(7, 1, brush, {5183.0, 5168.0});
    fine.begin(7, 1, brush, {5183.0, 5168.0});
    coarse.move({5185.0, 5168.0});
    for (const auto x : {5183.25, 5183.75, 5184.25, 5185.0}) {
        fine.move({x, 5168.0});
    }
    REQUIRE(coarse.stroke());
    REQUIRE(fine.stroke());
    CHECK(coarse.stroke()->generation == 7);
    CHECK(coarse.stroke()->sourcePlane == 1);
    CHECK(coarse.stroke()->dabs == fine.stroke()->dabs);
    REQUIRE(coarse.stroke()->dabs.size() == 5);
    CHECK(coarse.stroke()->dabs[2] == TerrainDab{5184.0, 5168.0});
    coarse.suspend();
    coarse.move({5192.0, 5168.0});
    REQUIRE(coarse.stroke()->dabs.size() == 6);
    CHECK(coarse.stroke()->dabs.back() == TerrainDab{5192.0, 5168.0});
    coarse.cancel();
    CHECK_FALSE(coarse.stroke());
}

namespace {

// Fixed World 004 contract fixture. This test backend exercises orchestration
// and native publication without duplicating World's production brush or codec.
class MillbankFixtureBackend final : public TerrainEditing {
public:
    explicit MillbankFixtureBackend(const eld::assets::region::RegionStore& maps) : maps_(maps) {}

    std::shared_ptr<const eld::assets::region::Region> terrain(std::uint16_t region) const override
    {
        return region == East && height_ != 68 ? std::make_shared<const eld::assets::region::Region>(candidateTerrain_) : maps_.read(region);
    }

    TerrainPreview preview(const TerrainStroke& stroke, const World&, const eld::world::SpawnSource&,
                           std::span<const TilePosition>) const override
    {
        TerrainPreview result;
        result.generation = stroke.generation;
        result.edit.corners.push_back({{5184, 5168, 0}, height_, height_ + 1});
        result.dependencies.nativeRegions = {East};
        result.dependencies.loadedRegions = {West, East};
        result.dependencies.renderNeighbors = {West};
        return result;
    }

    void apply(const TerrainEdit& edit, const World& world, const eld::world::SpawnSource&,
               std::span<const TilePosition>, const Publish& publish) override
    {
        const auto& corner = edit.corners.at(0);
        if (corner.beforeTicks != height_) {
            throw std::invalid_argument("Stale millbank corner");
        }
        auto next = region_fixture::decodeTerrain(payload(corner.afterTicks), East);
        AuthoringRegionUpdate update;
        update.terrain = {West, East};
        for (const auto region : update.terrain) {
            update.regions.push_back(*world.region(region));
        }
        publish(std::move(update));
        height_ = corner.afterTicks;
        candidateTerrain_ = std::move(next);
    }

    std::set<std::uint16_t> editedRegions() const override
    {
        return height_ == 68 ? std::set<std::uint16_t>{} : std::set<std::uint16_t>{East};
    }

    std::unique_ptr<TerrainEditing> clone(eld::world::TerrainSource) const override
    {
        return std::make_unique<MillbankFixtureBackend>(*this);
    }

private:
    static std::vector<std::uint8_t> payload(int height)
    {
        std::vector<std::uint8_t> native(eld::assets::region::Region::TileCount, 0);
        const auto corner = native.begin() + 48; // East region, plane 0, local (0,48).
        *corner = 1;
        native.insert(corner + 1, static_cast<std::uint8_t>(height));
        return native;
    }

    const eld::assets::region::RegionStore& maps_;
    eld::assets::region::Region candidateTerrain_;
    int height_ = 68;
};

} // namespace

TEST_CASE("Terrain and scenery share one generation, undo order, and native cache publication")
{
    const Fixture fixture;
    const eld::cache::Cache cache(fixture.root / "base");
    const eld::assets::region::RegionStore maps(cache);
    const eld::location::LocationStore definitions(cache);
    const eld::world::RegionLoader loader(maps, definitions);
    World world;
    world.insertRegion(loader.load(*maps.read(West)));
    world.insertRegion(loader.load(*maps.read(East)));
    MillbankFixtureBackend backend(maps);
    WorldSession editor(maps, definitions, {}, WorldSession::FirstNewId, {}, 1, &backend);
    std::set<std::uint16_t> terrainRebuilt;
    const auto publish = [&](PlacementUpdate update) {
        terrainRebuilt = update.terrain;
        for (auto& region : update.regions) {
            world.insertRegion(std::move(region));
        }
    };
    const auto stroke = [&](auto generation) { return TerrainStroke{generation, 0, {}, {{5184, 5168}}}; };
    auto candidate = editor.previewTerrain(stroke(editor.generation()), world, {});
    REQUIRE(candidate.edit.corners.size() == 1);
    CHECK(candidate.edit.corners.front().afterTicks == 69);
    CHECK(candidate.dependencies.nativeRegions == std::set<std::uint16_t>{East});

    auto rejected = candidate;
    rejected.findings.push_back({TerrainFinding::Kind::Error, {5184, 5168, 0}, "Protected support"});
    CHECK_THROWS(editor.applyTerrain(rejected, world, {}, publish));
    CHECK_THROWS(editor.applyTerrain(candidate, world, {}, [](auto) { throw std::runtime_error("Gpu prepare failed"); }));
    CHECK(editor.generation() == 0);
    CHECK_FALSE(editor.canUndo());
    CHECK(editor.terrainRegions().empty());

    editor.applyTerrain(candidate, world, {}, publish);
    CHECK(terrainRebuilt == std::set<std::uint16_t>{West, East});
    CHECK(editor.generation() == 1);
    CHECK_THROWS(editor.applyTerrain(candidate, world, {}, publish));
    const auto added = editor.create(1, 10, {Seam + 5, Y, 0});
    editor.apply({std::nullopt, added}, world, {}, publish);
    CHECK(editor.generation() == 2);
    editor.undo(world, {}, publish);
    CHECK_FALSE(editor.find(added.id));
    CHECK_FALSE(editor.terrainRegions().empty());
    editor.undo(world, {}, publish);
    CHECK(editor.terrainRegions().empty());
    editor.redo(world, {}, publish);
    CHECK(editor.terrainSnapshot(East)->tile(0, {0, 48}).height == -69 * 8);
    CHECK_FALSE(editor.find(added.id));
    editor.redo(world, {}, publish);
    REQUIRE(editor.find(added.id) == added);

    WorldRevisions workspace(fixture.root / "workspace", fixture.root / "base");
    const auto revision = workspace.save(editor, world, {Seam + 2, Y - 1, 0});
    const WorldRevisions reopened(fixture.root / "workspace", fixture.root / "base", revision);
    const eld::cache::Cache saved(reopened.cache());
    const eld::assets::region::RegionStore savedMaps(saved);
    CHECK(savedMaps.read(East)->tile(0, {0, 48}).height == -69 * 8);
    CHECK(savedMaps.read(East)->locations == editor.spawns(East));
    CHECK(savedMaps.read(West)->locations == maps.read(West)->locations);
    CHECK(savedMaps.read(West)->tile(0, {63, 48}).height == maps.read(West)->tile(0, {63, 48}).height);
    CHECK(savedMaps.read(East)->tile(0, {0, 48}).height != maps.read(East)->tile(0, {0, 48}).height);

    editor.undo(world, {}, publish);
    REQUIRE(editor.canRedo());
    editor.applyTerrain(editor.previewTerrain(stroke(editor.generation()), world, {}), world, {}, publish);
    CHECK_FALSE(editor.canRedo());
    CHECK_FALSE(editor.find(added.id));
    const auto secondRevision = workspace.save(editor, world, {Seam + 2, Y - 1, 0});
    CHECK(secondRevision != revision);
    CHECK(WorldRevisions(fixture.root / "workspace", fixture.root / "base").revision() == secondRevision);
    const eld::cache::Cache previous(WorldRevisions(fixture.root / "workspace", fixture.root / "base", revision)
                                         .cache());
    const eld::assets::region::RegionStore previousMaps(previous);
    CHECK(previousMaps.read(East)->tile(0, {0, 48}).height == -69 * 8);
    CHECK(previousMaps.read(East)->locations == savedMaps.read(East)->locations);
}
