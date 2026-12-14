#include <catch2/catch_test_macros.hpp>

#include <cstdlib>
#include <filesystem>
#include <fstream>

#include "archive/ArchiveHashes.h"
#include "binary/ByteWriter.h"
#include "cache/Cache.h"
#include "map/PlacementRevisions.h"
#include "map/RegionProvider.h"

namespace {
namespace fs = std::filesystem;
using eld::binary::ByteWriter;
using eld::binary::CompressionType;
using namespace eld::runtime::map;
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
        const auto makeRegion = [&](std::uint16_t region, const eld::map::MapLocationData& records) {
            index.writeU16(region);
            index.writeU16(maps.create({terrain, CompressionType::Gzip}));
            index.writeU16(maps.create({encodeLocationSpawns(records), CompressionType::Gzip}));
            index.writeU8(0);
        };
        const eld::map::MapLocationSpawn spawn{0, 0, 63, 20, 10, 0};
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

TEST_CASE("Native scenery encoding retains duplicate spawns and rejects unrepresentable records")
{
    const eld::map::MapLocationData spawns{{4, 1, 63, 0, 2, 3}, {4, 1, 63, 0, 2, 3},
                                         {130, 3, 63, 63, 22, 2}};
    const eld::map::LocationSpawnDecoder decoder;
    CHECK(decoder.decode(encodeLocationSpawns(spawns)) == spawns);
    CHECK(encodeLocationSpawns({}) == std::vector<std::uint8_t>{0});
    CHECK_THROWS(encodeLocationSpawns({spawns.back(), spawns.front()}));
    CHECK_THROWS(encodeLocationSpawns({{40000, 0, 0, 0, 10, 0}}));
}

TEST_CASE("Editor seam collision matches cold loads and undo preserves overlapping blockers and identities")
{
    const Fixture fixture;
    const eld::cache::Cache cache(fixture.root / "base");
    const eld::map::MapLoader maps(cache);
    const eld::location::LocationLoader definitions(cache);
    REQUIRE(definitions.data(1).width == 3);
    REQUIRE(definitions.data(1).length == 4);
    REQUIRE(definitions.data(0).width == 2);
    const RegionProvider provider(maps, definitions);
    World world;
    world.insertRegion(provider.load(West));
    world.insertRegion(provider.load(East));
    const TilePosition spill{Seam, Y, 0};
    REQUIRE(world.region(East)->collision.blocked(spill));
    CHECK_FALSE(world.canMove({Seam, Y + 1, 0}, spill));

    PlacementEditor editor(maps, definitions);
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
    const auto moved = PlacementEditor::at(second, {Seam + 2, Y, 0});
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

    auto workspace = PlacementRevisions(fixture.root / "workspace", fixture.root / "base");
    auto stale = PlacementRevisions(fixture.root / "workspace", fixture.root / "base");
    const auto revision = workspace.save(editor, world, {Seam, Y + 1, 0});
    CHECK_THROWS(stale.save(editor, world, {Seam, Y + 1, 0}));
    fs::create_directory(fixture.root / "workspace" / ".save-interrupted");
    CHECK(PlacementRevisions(fixture.root / "workspace", fixture.root / "base").revision() == revision);
    const PlacementRevisions reopened(fixture.root / "workspace", fixture.root / "base", revision);
    const eld::cache::Cache saved(reopened.cache());
    const eld::map::MapLoader savedMaps(saved);
    const eld::location::LocationLoader savedDefinitions(saved);
    const PlacementEditor recovered(savedMaps, savedDefinitions, reopened.identities(), reopened.nextId());
    CHECK(recovered.find(second.id) == moved);
    CHECK_FALSE(recovered.find(first.id));
    CHECK(RegionProvider(savedMaps, savedDefinitions).load(East).collision == world.region(East)->collision);
    CHECK(RegionProvider(maps, definitions).load(East).collision.blocked(spill));
    const auto later = workspace.save(editor, world, {Seam, Y + 1, 0});
    CHECK(later != revision);
    CHECK(fs::is_directory(reopened.cache()));
}

TEST_CASE("A building selection can move in one command and roll back as a unit")
{
    const Fixture fixture;
    const eld::cache::Cache cache(fixture.root / "base");
    const eld::map::MapLoader maps(cache);
    const eld::location::LocationLoader definitions(cache);
    const RegionProvider provider(maps, definitions);
    World world;
    world.insertRegion(provider.load(West));
    world.insertRegion(provider.load(East));
    PlacementEditor editor(maps, definitions);
    const auto shell = *editor.placementAt(West, 0);
    const auto furnishing = *editor.placementAt(West, 1);
    const auto movedShell = PlacementEditor::at(shell, {Seam + 2, Y, 0});
    const auto movedFurnishing = PlacementEditor::at(furnishing, {Seam + 4, Y, 0});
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
