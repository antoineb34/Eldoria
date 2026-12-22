#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "../support/CacheFixture.h"
#include "cache/IntegrityCheck.h"
#include "cache/NativeLayout.h"
#include "cache/Sector.h"

namespace {
namespace fs = std::filesystem;
using namespace eld;
using namespace eld::cache;
using Bytes = std::vector<std::uint8_t>;

void writeAt(const fs::path& path, std::streamoff offset, const Bytes& bytes) {
    std::fstream file(path, std::ios::binary | std::ios::in | std::ios::out);
    file.seekp(offset);
    file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    file.close();
    REQUIRE(file.good());
}

std::vector<Bytes> snapshot(const fs::path& root) {
    std::vector<Bytes> result;
    for (auto name : NativeLayout::files) {
        std::ifstream file(root / name, std::ios::binary);
        REQUIRE(file.good());
        result.emplace_back(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
    }
    return result;
}
}

TEST_CASE("DAT verification counts sparse slots and declared lengths without modifying the cache",
          "[forge][cache-profile]") {
    test::CacheFixture fixture;
    const auto cache = fixture.cache();
    auto config = cache.open(IndexId::Config);
    auto maps = cache.open(IndexId::Maps);
    CHECK(checkIntegrity(cache).valid());
    REQUIRE(config.create({{5}, binary::CompressionType::None}) == 0);
    config.update(0, {{7, 8}, binary::CompressionType::None}); // Leaves a full unreachable sector.
    REQUIRE(maps.create({Bytes(515, 0xab), binary::CompressionType::None}) == 0);
    fs::resize_file(fixture.indexPath(IndexId::Maps), IndexEntry::TotalSize * 3);
    const auto tail = maps.get(0).payload().sectors().front().header.nextSector;
    fs::resize_file(fixture.dataPath(), tail * Sector::TotalSize + Sector::HeaderSize + 3);

    const auto before = snapshot(fixture.root());
    const auto report = checkIntegrity(cache);
    REQUIRE(report.valid());
    CHECK(report.issues.empty());
    REQUIRE(report.indexes.size() == NativeLayout::indexes.size());
    CHECK(report.indexes.back().index == IndexId::Maps);
    CHECK(report.indexes.back().counts.storedBytes == 515);
    CHECK(report.indexes.back().counts.sectors == 2);
    CHECK(report.totals.slots == 4);
    CHECK(report.totals.files == 2);
    CHECK(report.totals.emptySlots == 2);
    CHECK(report.totals.storedBytes == 517);
    CHECK(report.totals.sectors == 3);
    CHECK(snapshot(fixture.root()) == before);
}

TEST_CASE("DAT verification reports the failing sector and native address",
          "[forge][cache-profile]") {
    test::CacheFixture fixture;
    const auto cache = fixture.cache();
    auto store = cache.open(IndexId::Models);
    REQUIRE(store.create({Bytes(513, 42), binary::CompressionType::None}) == 0);
    const auto path = fixture.dataPath();
    constexpr auto first = Sector::TotalSize;
    constexpr auto second = first * 2;
    std::uint32_t sector = 1;
    std::string expected;
    SECTION("file") {
        writeAt(path, first, {0, 1});
        expected = "file_id";
    }
    SECTION("chunk") {
        writeAt(path, first + 2, {0, 1});
        expected = "chunk_id";
    }
    SECTION("index") {
        writeAt(path, first + 7, {1});
        expected = "index_id";
    }
    SECTION("invalid header") {
        writeAt(path, first + 7, {0});
        expected = "invalid_header";
    }
    SECTION("early terminator") {
        writeAt(path, first + 4, {0, 0, 0});
        expected = "early_end";
    }
    SECTION("nonzero terminator") {
        writeAt(path, second + 4, {0, 0, 3});
        sector = 2;
        expected = "extra_sector";
    }
    SECTION("cycle") {
        writeAt(path, first + 4, {0, 0, 1});
        expected = "sector_cycle";
    }
    SECTION("out of bounds") {
        writeAt(path, first + 4, {255, 255, 255});
        sector = 0xffffff;
        expected = "sector_out_of_bounds";
    }
    SECTION("missing last payload byte") {
        fs::resize_file(path, second + Sector::HeaderSize);
        sector = 2;
        expected = "incomplete_sector";
    }
    const auto before = snapshot(fixture.root());
    const auto report = checkIntegrity(cache);
    REQUIRE_FALSE(report.valid());
    CHECK(report.totals.files == 1);
    CHECK(report.totals.issueCount == 1);
    REQUIRE(report.issues.size() == 1);
    CHECK(report.issues.front().code == expected);
    CHECK(report.issues.front().index == IndexId::Models);
    CHECK(report.issues.front().file == 0);
    CHECK(report.issues.front().sector == sector);
    CHECK(snapshot(fixture.root()) == before);
}

TEST_CASE("DAT verification rejects overlapping chains across indexes and orphaned short tails",
          "[forge][cache-profile]") {
    test::CacheFixture fixture;
    const auto cache = fixture.cache();
    REQUIRE(cache.open(IndexId::Config).create({Bytes(513), binary::CompressionType::None}) == 0);
    SECTION("another index names an interior sector") {
        writeAt(fixture.indexPath(IndexId::Animations), 0, {0, 0, 1, 0, 0, 2});
        const auto report = checkIntegrity(cache);
        REQUIRE_FALSE(report.valid());
        REQUIRE(report.issues.size() == 1);
        CHECK(report.issues.front().code == "shared_sector");
        CHECK(report.issues.front().index == IndexId::Animations);
        CHECK(report.issues.front().sector == 2);
    }
    SECTION("a partial sector outside all chains") {
        writeAt(fixture.dataPath(), Sector::TotalSize * 3, {1});
        const auto report = checkIntegrity(cache);
        REQUIRE_FALSE(report.valid());
        REQUIRE(report.issues.size() == 1);
        CHECK(report.issues.front().code == "unowned_tail");
        CHECK_FALSE(report.issues.front().index);
    }
}

TEST_CASE("IDX failures are bounded and do not hide later indexes",
          "[forge][cache-profile]") {
    test::CacheFixture fixture;
    const auto cache = fixture.cache();
    REQUIRE(cache.open(IndexId::Maps).create({{7}, binary::CompressionType::None}) == 0);
    writeAt(fixture.indexPath(IndexId::Config), 0, {0, 1});
    fs::resize_file(fixture.indexPath(IndexId::Models), IndexEntry::TotalSize * 65537);
    Bytes broken;
    for (unsigned i = 0; i < 40; ++i)
        broken.insert(broken.end(), {0, 0, 1, 0, 0, 0});
    writeAt(fixture.indexPath(IndexId::Midi), 0, broken);

    const auto report = checkIntegrity(cache);
    REQUIRE_FALSE(report.valid());
    REQUIRE(report.issues.size() == 32);
    CHECK(report.totals.issueCount == 42);
    CHECK(report.issues.front().code == "invalid_index");
    CHECK_FALSE(report.issues.front().file);
    CHECK(report.issues[2].code == "invalid_entry");
    CHECK(report.issues[2].file == 0);
    REQUIRE(report.indexes.size() == 5);
    CHECK(report.indexes[3].counts.issueCount == 40);
    CHECK(report.indexes[4].counts.files == 1);
    CHECK(report.indexes[4].counts.issueCount == 0);
}

TEST_CASE("DAT verification accepts the last 16-bit file ID after sparse and inconsistent slots",
          "[forge][cache-profile]") {
    test::CacheFixture fixture;
    const auto cache = fixture.cache();
    const auto index = fixture.indexPath(IndexId::Config);
    writeAt(index, 65535 * IndexEntry::TotalSize, {0, 0, 1, 0, 0, 1});
    writeAt(fixture.dataPath(), Sector::TotalSize, {255, 255, 0, 0, 0, 0, 0, 1, 42});
    const auto clean = checkIntegrity(cache);
    REQUIRE(clean.valid());
    CHECK(clean.totals.slots == 65536);
    CHECK(clean.totals.emptySlots == 65535);
    CHECK(clean.totals.files == 1);

    writeAt(index, 65534 * IndexEntry::TotalSize, {0, 0, 0, 0, 0, 1});
    const auto damaged = checkIntegrity(cache);
    REQUIRE_FALSE(damaged.valid());
    REQUIRE(damaged.issues.size() == 1);
    CHECK(damaged.issues.front().code == "invalid_entry");
    CHECK(damaged.issues.front().file == 65534);
    CHECK(damaged.totals.emptySlots == 65534);
    CHECK(damaged.totals.files == 1);
}

TEST_CASE("DAT verification fails closed when the data file disappears",
          "[forge][cache-profile]") {
    test::CacheFixture fixture;
    const auto cache = fixture.cache();
    REQUIRE(fs::remove(fixture.dataPath()));
    const auto report = checkIntegrity(cache);
    REQUIRE_FALSE(report.valid());
    REQUIRE(report.issues.size() == 1);
    CHECK(report.totals.issueCount == 1);
    CHECK(report.issues.front().code == "dat_unreadable");
    CHECK_FALSE(fs::exists(fixture.dataPath()));
}
