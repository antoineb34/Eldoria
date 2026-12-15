#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <limits>
#include <random>
#include <stdexcept>

#include "binary/ByteWriter.h"
#include "cache/Cache.h"
#include "cache/Sector.h"
#include "cache/Store.h"

namespace {

namespace fs = std::filesystem;
using eld::binary::ByteWriter;
using eld::binary::CompressionType;
using eld::cache::Cache;
using eld::cache::FileIdAllocationPolicy;
using eld::cache::IndexEntry;
using eld::cache::IndexId;
using eld::cache::Sector;
using eld::cache::Store;

constexpr auto MaximumFileId = std::numeric_limits<std::uint16_t>::max();
constexpr auto EntrySize = IndexEntry::TotalSize;
const std::vector<std::uint8_t> OriginalPayload{42};

class CacheFixture {
public:
    CacheFixture() {
        auto pattern = (fs::temp_directory_path() / "eldoria-cache-test-XXXXXX").string();
        const char* created = ::mkdtemp(pattern.data());
        REQUIRE(created != nullptr);
        root = created;
        dataPath = root / "main_file_cache.dat";
        indexPath = indexPathFor(IndexId::Models);
        REQUIRE(std::ofstream(dataPath, std::ios::binary).is_open());
        for (const auto id : {IndexId::Config, IndexId::Models, IndexId::Animations,
                              IndexId::Midi, IndexId::Maps}) {
            REQUIRE(std::ofstream(indexPathFor(id), std::ios::binary).is_open());
        }
    }

    ~CacheFixture() {
        std::error_code error;
        fs::remove_all(root, error);
    }

    Store open() const {
        return Store(dataPath, {IndexId::Models, indexPath});
    }

    Cache openCache() const {
        return Cache(root);
    }

    fs::path indexPathFor(IndexId id) const {
        return root / ("main_file_cache.idx" + std::to_string(static_cast<unsigned int>(id)));
    }

    void writeIndex(std::initializer_list<IndexEntry> entries) const {
        ByteWriter bytes;
        for (const auto& entry : entries) {
            bytes.writeU24(entry.size);
            bytes.writeU24(entry.firstSector);
        }
        std::ofstream index(indexPath, std::ios::binary);
        index.write(reinterpret_cast<const char*>(bytes.data().data()), bytes.size());
        index.close();
        REQUIRE(index.good());
    }

    void fillBeforeMaximumFileId() const {
        // Write valid native records directly to avoid scanning a growing index for each file.
        std::ofstream data(dataPath, std::ios::binary);
        std::ofstream index(indexPath, std::ios::binary);
        ByteWriter sector;
        sector.resize(Sector::TotalSize);
        data.write(reinterpret_cast<const char*>(sector.data().data()), sector.size());
        sector.setU8(Sector::HeaderSize - 1, static_cast<std::uint8_t>(IndexId::Models) + 1);
        sector.setU8(Sector::HeaderSize, OriginalPayload.front());

        ByteWriter entry;
        entry.writeU24(OriginalPayload.size());
        entry.writeU24(0);
        for (std::uint32_t fileId = 0; fileId < MaximumFileId; ++fileId) {
            sector.setU16(0, static_cast<std::uint16_t>(fileId));
            data.write(reinterpret_cast<const char*>(sector.data().data()), sector.size());
            entry.setU24(IndexEntry::SizeFieldSize, fileId + 1);
            index.write(reinterpret_cast<const char*>(entry.data().data()), entry.size());
        }
        data.close();
        index.close();
        REQUIRE(data.good());
        REQUIRE(index.good());
    }

    fs::path dataPath;
    fs::path indexPath;

private:
    fs::path root;
};

std::vector<std::uint8_t> readBytes(const fs::path& path) {
    std::ifstream input(path, std::ios::binary);
    REQUIRE(input.is_open());
    return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}

}

TEST_CASE("Cache sector format has the expected size") {
    REQUIRE(eld::cache::Sector::HeaderSize == 8);
    REQUIRE(eld::cache::Sector::DataSize == 512);
    REQUIRE(eld::cache::Sector::TotalSize == 520);
}

TEST_CASE("Cache enumeration and lookup distinguish occupied slots from missing IDs") {
    const CacheFixture fixture;
    const auto store = fixture.open();
    CHECK(store.list().empty());
    CHECK(store.count() == 0);
    CHECK_FALSE(store.find(0).has_value());
    CHECK_FALSE(store.contains(MaximumFileId));
    CHECK_THROWS_AS(store.get(0), std::out_of_range);

    fixture.writeIndex({{}, {0x012345, 0x0abcde}, {}, {}, {1, 0xffffff}, {}});

    const auto entries = store.list();
    REQUIRE(entries.size() == 2);
    CHECK(store.count() == 2);
    CHECK(entries[0].fileId == 1);
    CHECK(entries[0].indexEntry.size == 0x012345);
    CHECK(entries[0].indexEntry.firstSector == 0x0abcde);
    CHECK(entries[1].fileId == 4);
    CHECK(entries[1].indexEntry.firstSector == 0xffffff);

    const auto entry = store.find(4);
    REQUIRE(entry.has_value());
    CHECK(entry->fileId == 4);
    CHECK(entry->indexEntry.size == 1);
    CHECK(entry->indexEntry.firstSector == 0xffffff);
    CHECK(store.contains(1));
    CHECK_FALSE(store.find(0).has_value());
    CHECK_FALSE(store.find(2).has_value());
    CHECK_FALSE(store.find(5).has_value());
    CHECK_FALSE(store.find(6).has_value());
    CHECK_THROWS_AS(store.get(5), std::runtime_error);
}

TEST_CASE("An unreadable cache index is an error for lookup and enumeration") {
    const CacheFixture fixture;
    const auto store = fixture.open();
    REQUIRE(fs::remove(fixture.indexPath));
    CHECK_THROWS_AS(store.find(0), std::runtime_error);
    CHECK_THROWS_AS(store.list(), std::runtime_error);
    CHECK_THROWS_AS(store.count(), std::runtime_error);
}

TEST_CASE("Both cache allocation policies start at zero and write readable sectors") {
    const auto policy = GENERATE(FileIdAllocationPolicy::Reuse, FileIdAllocationPolicy::Append);
    const CacheFixture fixture;
    auto store = fixture.open();
    const std::vector<std::uint8_t> payload(Sector::DataSize + 1, 73);

    REQUIRE(store.create({payload, CompressionType::None}, policy) == 0);
    REQUIRE(store.create({OriginalPayload, CompressionType::Gzip}, policy) == 1);
    CHECK(store.get(0).getBytes() == payload);
    CHECK(store.get(1).getBytes() == OriginalPayload);
    CHECK(fs::file_size(fixture.indexPath) == 2 * EntrySize);
}

TEST_CASE("Cache compression detection reads the prefix of a multisector payload") {
    const auto type = GENERATE(CompressionType::None, CompressionType::Gzip, CompressionType::Bzip2);
    const CacheFixture fixture;
    auto store = fixture.open();
    std::mt19937 random(317);
    std::vector<std::uint8_t> payload(2048);
    for (auto& byte : payload) {
        byte = static_cast<std::uint8_t>(random());
    }

    const auto id = store.create({payload, type});
    const auto file = store.get(id);
    REQUIRE(file.getEntry().size > Sector::DataSize);
    CHECK(file.getCompressionType() == type);
    CHECK(file.getBytes() == payload);
}

TEST_CASE("An incomplete compression signature remains an uncompressed cache payload") {
    const CacheFixture fixture;
    auto store = fixture.open();
    const auto payload = GENERATE(
        std::vector<std::uint8_t>{0x1f},
        std::vector<std::uint8_t>{'B', 'Z', 'h'}
    );
    const auto file = store.get(store.create({payload, CompressionType::None}));
    CHECK(file.getCompressionType() == CompressionType::None);
    CHECK(file.getBytes() == payload);
}

TEST_CASE("Cache allocation preserves existing files and respects internal and trailing gaps") {
    const CacheFixture fixture;
    auto store = fixture.open();
    REQUIRE(store.create({OriginalPayload, CompressionType::None}) == 0);
    fs::resize_file(fixture.indexPath, 3 * EntrySize);
    REQUIRE(store.create({OriginalPayload, CompressionType::Gzip}, FileIdAllocationPolicy::Append) == 3);
    fs::resize_file(fixture.indexPath, 5 * EntrySize);

    const auto originalIndex = readBytes(fixture.indexPath);
    const auto originalData = readBytes(fixture.dataPath);
    const std::vector<std::uint8_t> payload{5, 6, 7};

    SECTION("Append leaves all previous slots byte-for-byte intact") {
        REQUIRE(store.create({payload, CompressionType::Gzip}, FileIdAllocationPolicy::Append) == 5);
        auto index = readBytes(fixture.indexPath);
        REQUIRE(index.size() == originalIndex.size() + EntrySize);
        index.resize(originalIndex.size());
        CHECK(index == originalIndex);
        CHECK(store.get(5).getBytes() == payload);
    }

    SECTION("Reuse changes only the first empty slot") {
        REQUIRE(store.create({payload, CompressionType::None}, FileIdAllocationPolicy::Reuse) == 1);
        auto index = readBytes(fixture.indexPath);
        REQUIRE(index.size() == originalIndex.size());
        std::fill_n(index.begin() + EntrySize, EntrySize, 0);
        CHECK(index == originalIndex);
        CHECK(store.get(1).getBytes() == payload);
    }

    SECTION("Default creation reuses the first empty slot") {
        REQUIRE(store.create({payload, CompressionType::None}) == 1);
        CHECK(store.get(1).getBytes() == payload);
    }

    CHECK(store.get(0).getBytes() == OriginalPayload);
    CHECK(store.get(3).getBytes() == OriginalPayload);
    auto data = readBytes(fixture.dataPath);
    REQUIRE(data.size() > originalData.size());
    data.resize(originalData.size());
    CHECK(data == originalData);
}

TEST_CASE("Cache updates replace the indexed chain and preserve existing sectors") {
    const CacheFixture fixture;
    auto store = fixture.open();
    const auto target = store.create({OriginalPayload, CompressionType::None});
    const auto neighbor = store.create({OriginalPayload, CompressionType::Gzip});
    const auto originalIndex = readBytes(fixture.indexPath);
    const auto originalData = readBytes(fixture.dataPath);

    CHECK_THROWS_AS(store.update(neighbor + 1, {{}, CompressionType::None}), std::out_of_range);
    CHECK_THROWS_AS(store.update(target, {{}, CompressionType::None}), std::invalid_argument);
    CHECK(readBytes(fixture.indexPath) == originalIndex);
    CHECK(readBytes(fixture.dataPath) == originalData);

    const std::vector<std::uint8_t> replacement(Sector::DataSize + 1, 73);
    store.update(target, {replacement, CompressionType::None});
    CHECK(store.get(target).getBytes() == replacement);
    CHECK(store.get(neighbor).getBytes() == OriginalPayload);

    const auto index = readBytes(fixture.indexPath);
    REQUIRE(index.size() == originalIndex.size());
    CHECK(std::equal(index.begin() + EntrySize, index.end(), originalIndex.begin() + EntrySize));
    const auto data = readBytes(fixture.dataPath);
    REQUIRE(data.size() > originalData.size());
    CHECK(std::equal(originalData.begin(), originalData.end(), data.begin()));
}

TEST_CASE("Both cache allocation policies can allocate the final ID and reject a full index") {
    const auto policy = GENERATE(FileIdAllocationPolicy::Reuse, FileIdAllocationPolicy::Append);
    const CacheFixture fixture;
    fixture.fillBeforeMaximumFileId();
    auto store = fixture.open();
    const auto originalIndex = readBytes(fixture.indexPath);
    const std::vector<std::uint8_t> payload{10, 20};

    REQUIRE(store.create({payload, CompressionType::None}, policy) == MaximumFileId);
    CHECK(store.get(MaximumFileId).getBytes() == payload);
    CHECK(store.get(MaximumFileId - 1).getBytes() == OriginalPayload);
    CHECK(store.get(0).getBytes() == OriginalPayload);
    const auto entries = store.list();
    REQUIRE(entries.size() == std::size_t{MaximumFileId} + 1);
    CHECK(entries.front().fileId == 0);
    CHECK(entries.back().fileId == MaximumFileId);
    CHECK(store.count() == entries.size());
    const auto fullIndex = readBytes(fixture.indexPath);
    const auto fullDataSize = fs::file_size(fixture.dataPath);
    REQUIRE(fullIndex.size() == originalIndex.size() + EntrySize);
    CHECK(std::equal(originalIndex.begin(), originalIndex.end(), fullIndex.begin()));

    CHECK_THROWS_AS(store.create({payload, CompressionType::None}, policy), std::runtime_error);
    CHECK(readBytes(fixture.indexPath) == fullIndex);
    CHECK(fs::file_size(fixture.dataPath) == fullDataSize);
}

TEST_CASE("Cache index at native capacity allows reuse of gaps but cannot append") {
    const CacheFixture fixture;
    auto store = fixture.open();
    fs::resize_file(fixture.indexPath, (std::size_t{MaximumFileId} + 1) * EntrySize);
    const auto originalIndex = readBytes(fixture.indexPath);

    CHECK_THROWS_AS(store.create({OriginalPayload, CompressionType::None}, FileIdAllocationPolicy::Append),
                    std::runtime_error);
    CHECK(readBytes(fixture.indexPath) == originalIndex);
    CHECK(fs::file_size(fixture.dataPath) == 0);
    REQUIRE(store.create({OriginalPayload, CompressionType::None}, FileIdAllocationPolicy::Reuse) == 0);
    CHECK(store.get(0).getBytes() == OriginalPayload);
    CHECK_FALSE(store.contains(MaximumFileId));
    CHECK(fs::file_size(fixture.indexPath) == originalIndex.size());
}

TEST_CASE("Both cache allocation policies reject invalid index data before writing") {
    const auto policy = GENERATE(FileIdAllocationPolicy::Reuse, FileIdAllocationPolicy::Append);
    const CacheFixture fixture;
    auto store = fixture.open();
    REQUIRE(store.create({OriginalPayload, CompressionType::None}) == 0);
    const auto existingEntry = store.get(0).getEntry();
    std::uint16_t badFileId = 0;

    SECTION("Partial index entry") {
        fs::resize_file(fixture.indexPath, 2 * EntrySize - 1);
        badFileId = 1;
        CHECK_THROWS_AS(store.find(0), std::runtime_error);
        CHECK_THROWS_AS(store.find(MaximumFileId), std::runtime_error);
    }
    SECTION("Index exceeds the native ID range") {
        fs::resize_file(fixture.indexPath, (std::size_t{MaximumFileId} + 2) * EntrySize);
    }
    SECTION("An entry after a gap has a size but no first sector") {
        fixture.writeIndex({existingEntry, {}, {1, 0}});
        badFileId = 2;
        CHECK_FALSE(store.find(1).has_value());
    }
    SECTION("An entry after a gap has a first sector but no size") {
        fixture.writeIndex({existingEntry, {}, {0, 1}});
        badFileId = 2;
        CHECK_FALSE(store.find(1).has_value());
    }

    const auto originalIndex = readBytes(fixture.indexPath);
    const auto originalData = readBytes(fixture.dataPath);
    CHECK_THROWS_AS(store.find(badFileId), std::runtime_error);
    CHECK_THROWS_AS(store.get(badFileId), std::runtime_error);
    CHECK_THROWS_AS(store.list(), std::runtime_error);
    CHECK_THROWS_AS(store.count(), std::runtime_error);
    CHECK_THROWS_AS(store.update(badFileId, {OriginalPayload, CompressionType::None}), std::runtime_error);
    CHECK_THROWS_AS(store.create({OriginalPayload, CompressionType::None}, policy), std::runtime_error);
    CHECK(readBytes(fixture.indexPath) == originalIndex);
    CHECK(readBytes(fixture.dataPath) == originalData);
}


TEST_CASE("A standalone store writes after its own valid short final sector") {
    const auto policy = GENERATE(FileIdAllocationPolicy::Reuse, FileIdAllocationPolicy::Append);
    const auto padding = GENERATE(0, 11);
    const CacheFixture fixture;
    auto store = fixture.open();
    const std::vector<std::uint8_t> original(Sector::DataSize + 3, 71);
    const auto existing = store.create({original, CompressionType::None});
    constexpr auto tailSector = 2;
    fs::resize_file(
        fixture.dataPath, tailSector * Sector::TotalSize + Sector::HeaderSize + 3 + padding
    );
    const auto previousData = readBytes(fixture.dataPath);
    REQUIRE(store.get(existing).getBytes() == original);

    SECTION("Allocation starts at the next sector boundary") {
        const auto added = store.create({OriginalPayload, CompressionType::None}, policy);
        const auto file = store.get(added);
        CHECK(file.getEntry().firstSector == tailSector + 1);
        CHECK(file.getBytes() == OriginalPayload);
        CHECK(store.get(existing).getBytes() == original);
    }
    SECTION("Replacing the tail owner still validates and preserves its old bytes") {
        store.update(existing, {OriginalPayload, CompressionType::None});
        const auto file = store.get(existing);
        CHECK(file.getEntry().firstSector == tailSector + 1);
        CHECK(file.getBytes() == OriginalPayload);
    }

    const auto data = readBytes(fixture.dataPath);
    REQUIRE(data.size() == (tailSector + 2) * Sector::TotalSize);
    CHECK(std::equal(previousData.begin(), previousData.end(), data.begin()));
}

TEST_CASE("A store validates a short sector owned by a different cache index") {
    const CacheFixture fixture;
    auto maps = fixture.openCache().open(IndexId::Maps);
    auto models = fixture.openCache().open(IndexId::Models);
    const auto mapId = maps.create({OriginalPayload, CompressionType::None});
    const std::vector<std::uint8_t> ownerPayload(Sector::DataSize + 3, 82);
    const auto modelId = models.create({ownerPayload, CompressionType::None});
    constexpr auto tailSector = 3;
    fs::resize_file(fixture.dataPath, tailSector * Sector::TotalSize + Sector::HeaderSize + 3);
    const auto previousData = readBytes(fixture.dataPath);
    const auto modelIndex = readBytes(fixture.indexPath);
    REQUIRE(models.get(modelId).getBytes() == ownerPayload);

    const std::vector<std::uint8_t> payload{17, 23};
    SECTION("Append leaves the owner's IDX and payload intact") {
        const auto appended = maps.create({payload, CompressionType::None}, FileIdAllocationPolicy::Append);
        CHECK(appended == mapId + 1);
        CHECK(maps.get(appended).getEntry().firstSector == tailSector + 1);
        CHECK(maps.get(appended).getBytes() == payload);
        CHECK(maps.get(mapId).getBytes() == OriginalPayload);
    }
    SECTION("Replacement keeps the file ID and writes a new chain") {
        maps.update(mapId, {payload, CompressionType::None});
        CHECK(maps.get(mapId).getEntry().firstSector == tailSector + 1);
        CHECK(maps.get(mapId).getBytes() == payload);
    }

    const auto data = readBytes(fixture.dataPath);
    REQUIRE(data.size() == (tailSector + 2) * Sector::TotalSize);
    CHECK(std::equal(previousData.begin(), previousData.end(), data.begin()));
    CHECK(readBytes(fixture.indexPath) == modelIndex);
    CHECK(models.get(modelId).getBytes() == ownerPayload);
}

TEST_CASE("Invalid short cache sectors prevent appending and replacement before any write") {
    const CacheFixture fixture;
    const auto cache = fixture.openCache();
    auto maps = cache.open(IndexId::Maps);
    auto models = cache.open(IndexId::Models);
    REQUIRE(maps.create({OriginalPayload, CompressionType::None}) == 0);
    const std::vector<std::uint8_t> ownerPayload(Sector::DataSize + 3, 82);
    REQUIRE(models.create({ownerPayload, CompressionType::None}) == 0);
    constexpr auto tailOffset = 3 * Sector::TotalSize;
    constexpr auto indexMarker = Sector::HeaderSize - 1;
    ByteWriter dat(readBytes(fixture.dataPath));
    dat.resize(tailOffset + Sector::HeaderSize + 3);

    SECTION("The reserved sector is incomplete") {
        dat.resize(Sector::HeaderSize);
    }
    SECTION("The tail header is incomplete") {
        dat.resize(tailOffset + Sector::HeaderSize - 1);
    }
    SECTION("Indexed payload bytes are missing") {
        dat.resize(tailOffset + Sector::HeaderSize + 2);
    }
    SECTION("The header names an invalid index") {
        dat.setU8(tailOffset + indexMarker, 6);
    }
    SECTION("The header names an absent slot") {
        dat.setU16(tailOffset, 1);
    }
    SECTION("The owner index record is incomplete") {
        fs::resize_file(fixture.indexPath, EntrySize - 1);
    }
    SECTION("The tail has the wrong chunk ID") {
        dat.setU16(tailOffset + 2, 2);
    }
    SECTION("The tail continues beyond the declared payload") {
        dat.setU24(tailOffset + 4, 4);
    }
    SECTION("An earlier sector fails validation") {
        dat.setU24(2 * Sector::TotalSize + 4, 0);
    }
    SECTION("An existing file matches the tail header but its chain ends elsewhere") {
        dat.setU16(tailOffset + 2, 0);
        dat.setU8(tailOffset + indexMarker, static_cast<std::uint8_t>(IndexId::Maps) + 1);
    }

    {
        std::ofstream stream(fixture.dataPath, std::ios::binary | std::ios::trunc);
        stream.write(reinterpret_cast<const char*>(dat.data().data()), dat.size());
        stream.close();
        REQUIRE(stream.good());
    }
    const auto mapIndexPath = fixture.indexPathFor(IndexId::Maps);
    const auto mapIndex = readBytes(mapIndexPath);
    const auto modelIndex = readBytes(fixture.indexPath);
    CHECK_THROWS_AS(maps.create({OriginalPayload, CompressionType::None}, FileIdAllocationPolicy::Append),
                    std::runtime_error);
    CHECK_THROWS_AS(maps.update(0, {OriginalPayload, CompressionType::None}), std::runtime_error);
    CHECK_THROWS_AS(models.update(0, {OriginalPayload, CompressionType::None}), std::runtime_error);
    CHECK(readBytes(fixture.dataPath) == dat.data());
    CHECK(readBytes(mapIndexPath) == mapIndex);
    CHECK(readBytes(fixture.indexPath) == modelIndex);
}

TEST_CASE("A standalone store cannot extend a partial sector with an unavailable owner index") {
    const CacheFixture fixture;
    auto maps = fixture.openCache().open(IndexId::Maps);
    const auto id = maps.create({OriginalPayload, CompressionType::None});
    fs::resize_file(fixture.dataPath, Sector::TotalSize + Sector::HeaderSize + OriginalPayload.size());
    const auto previous = readBytes(fixture.dataPath);
    const auto ownerIndex = readBytes(fixture.indexPathFor(IndexId::Maps));
    REQUIRE(maps.get(id).getBytes() == OriginalPayload);

    auto standalone = fixture.open();
    CHECK_THROWS_AS(standalone.create({OriginalPayload, CompressionType::None}), std::runtime_error);
    CHECK(readBytes(fixture.dataPath) == previous);
    CHECK(readBytes(fixture.indexPath).empty());
    CHECK(readBytes(fixture.indexPathFor(IndexId::Maps)) == ownerIndex);
}
