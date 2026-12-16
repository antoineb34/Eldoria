#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers.hpp>

#include <algorithm>
#include <array>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <limits>
#include <random>
#include <span>
#include <stdexcept>
#include <type_traits>

#include "binary/ByteWriter.h"
#include "cache/Cache.h"
#include "cache/Sector.h"
#include "cache/Store.h"
#include "cache/Writer.h"

namespace {

namespace fs = std::filesystem;
using eld::binary::ByteWriter;
using eld::binary::CompressionType;
using eld::cache::Cache;
using eld::cache::FileIdAllocationPolicy;
using eld::cache::Index;
using eld::cache::IndexEntry;
using eld::cache::IndexId;
using eld::cache::Sector;
using eld::cache::Store;
using eld::cache::Writer;

static_assert(!std::is_default_constructible_v<Store>);
static_assert(!std::is_constructible_v<Store, fs::path, Index>);
static_assert(!std::is_constructible_v<Store, fs::path, Index, std::vector<Index>>);
static_assert(!std::is_default_constructible_v<Writer>);
static_assert(!std::is_constructible_v<Writer, std::vector<Index>>);
static_assert(!std::is_copy_constructible_v<Writer>);
static_assert(!std::is_move_constructible_v<Writer>);

template<class T>
concept PublicCacheWriter = requires(const T& writer, const fs::path& path, const Index& index) {
    writer.createFile(path, index, {}, FileIdAllocationPolicy::Reuse);
} || requires(const T& writer, const fs::path& path, const Index& index) {
    writer.updateFile(path, index, 0, {});
};

static_assert(!PublicCacheWriter<Writer>);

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
        for (const auto id : {IndexId::Config, IndexId::Models, IndexId::Animations, IndexId::Midi, IndexId::Maps}) {
            REQUIRE(std::ofstream(indexPathFor(id), std::ios::binary).is_open());
        }
    }

    ~CacheFixture() {
        std::error_code error;
        fs::remove_all(root, error);
    }

    Store open() const {
        return cache().open(IndexId::Models);
    }

    Cache cache() const {
        return Cache(root);
    }

    fs::path indexPathFor(IndexId id) const {
        return root / ("main_file_cache.idx" + std::to_string(static_cast<unsigned int>(id)));
    }

    void writeIndex(std::initializer_list<IndexEntry> entries, IndexId id = IndexId::Models) const {
        ByteWriter bytes;
        for (const auto& entry : entries) {
            bytes.writeU24(entry.size);
            bytes.writeU24(entry.firstSector);
        }
        std::ofstream index(indexPathFor(id), std::ios::binary);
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
    CHECK(store.get(0).decodedBytes() == payload);
    CHECK(store.get(1).decodedBytes() == OriginalPayload);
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
    CHECK(file.id() == id);
    REQUIRE(file.entry().size > Sector::DataSize);
    CHECK(file.payload().count() == (file.entry().size + Sector::DataSize - 1) / Sector::DataSize);
    CHECK(file.compression() == type);
    CHECK(file.storedBytes() == eld::binary::compress(payload, type));
    CHECK(file.decodedBytes() == payload);
}

TEST_CASE("An incomplete compression signature remains an uncompressed cache payload") {
    const CacheFixture fixture;
    auto store = fixture.open();
    const auto payload = GENERATE(
        std::vector<std::uint8_t>{0x1f},
        std::vector<std::uint8_t>{'B', 'Z', 'h'}
    );
    const auto file = store.get(store.create({payload, CompressionType::None}));
    CHECK(file.compression() == CompressionType::None);
    CHECK(file.storedBytes() == payload);
    CHECK(file.decodedBytes() == payload);
}

TEST_CASE("Cache reads reject malformed sector chains and headers") {
    const CacheFixture fixture;
    auto store = fixture.open();
    const auto id = store.create({std::vector<std::uint8_t>(Sector::DataSize + 3, 23), CompressionType::None});
    const auto first = store.get(id).entry().firstSector * Sector::TotalSize;
    const auto last = first + Sector::TotalSize;
    ByteWriter dat(readBytes(fixture.dataPath));
    const char* expectedError = nullptr;

    SECTION("The index declares more payload than the DAT contains") {
        dat.resize(last + Sector::HeaderSize + 2);
        expectedError = "Cache sector is incomplete";
    }
    SECTION("The chain ends before the indexed size") {
        dat.setU24(first + 4, 0);
        expectedError = "Cache sector chain ended before the complete file was read";
    }
    SECTION("The chain continues after the indexed size") {
        dat.setU24(last + 4, 1);
        expectedError = "Cache sector chain continues beyond the declared file size";
    }
    SECTION("The file ID is incorrect") {
        dat.setU16(last, id + 1);
        expectedError = "Cache sector contains an unexpected file ID";
    }
    SECTION("The chunk ID is incorrect") {
        dat.setU16(last + 2, 0);
        expectedError = "Cache sector contains an unexpected chunk ID";
    }
    SECTION("The index ID is incorrect") {
        dat.setU8(last + Sector::HeaderSize - 1, static_cast<std::uint8_t>(IndexId::Midi) + 1);
        expectedError = "Cache sector belongs to a different index";
    }

    std::ofstream output(fixture.dataPath, std::ios::binary | std::ios::trunc);
    output.write(reinterpret_cast<const char*>(dat.data().data()), dat.size());
    output.close();
    REQUIRE(output.good());
    REQUIRE(expectedError);
    CHECK_THROWS_WITH(store.get(id), expectedError);
}

TEST_CASE("Cache rejects empty stored payloads before changing DAT or IDX") {
    const CacheFixture fixture;
    auto store = fixture.open();
    const auto id = store.create({OriginalPayload, CompressionType::None});
    const auto index = readBytes(fixture.indexPath);
    const auto data = readBytes(fixture.dataPath);

    CHECK_THROWS_AS(store.create({{}, CompressionType::None}), std::invalid_argument);
    CHECK_THROWS_AS(store.update(id, {{}, CompressionType::None}), std::invalid_argument);
    CHECK(readBytes(fixture.indexPath) == index);
    CHECK(readBytes(fixture.dataPath) == data);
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
        CHECK(store.get(5).decodedBytes() == payload);
    }

    SECTION("Reuse changes only the first empty slot") {
        REQUIRE(store.create({payload, CompressionType::None}, FileIdAllocationPolicy::Reuse) == 1);
        auto index = readBytes(fixture.indexPath);
        REQUIRE(index.size() == originalIndex.size());
        std::fill_n(index.begin() + EntrySize, EntrySize, 0);
        CHECK(index == originalIndex);
        CHECK(store.get(1).decodedBytes() == payload);
    }

    SECTION("Default creation reuses the first empty slot") {
        REQUIRE(store.create({payload, CompressionType::None}) == 1);
        CHECK(store.get(1).decodedBytes() == payload);
    }

    CHECK(store.get(0).decodedBytes() == OriginalPayload);
    CHECK(store.get(3).decodedBytes() == OriginalPayload);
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
    CHECK(store.get(target).decodedBytes() == replacement);
    CHECK(store.get(neighbor).decodedBytes() == OriginalPayload);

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
    CHECK(store.get(MaximumFileId).decodedBytes() == payload);
    CHECK(store.get(MaximumFileId - 1).decodedBytes() == OriginalPayload);
    CHECK(store.get(0).decodedBytes() == OriginalPayload);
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
    CHECK(store.get(0).decodedBytes() == OriginalPayload);
    CHECK_FALSE(store.contains(MaximumFileId));
    CHECK(fs::file_size(fixture.indexPath) == originalIndex.size());
}

TEST_CASE("Both cache allocation policies reject invalid index data before writing") {
    const auto policy = GENERATE(FileIdAllocationPolicy::Reuse, FileIdAllocationPolicy::Append);
    const CacheFixture fixture;
    auto store = fixture.open();
    REQUIRE(store.create({OriginalPayload, CompressionType::None}) == 0);
    const auto existingEntry = store.get(0).entry();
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

TEST_CASE("A store extends its own valid short DAT tail", "[short-dat-tail]") {
    const auto policy = GENERATE(FileIdAllocationPolicy::Reuse, FileIdAllocationPolicy::Append);
    const auto extraBytes = GENERATE(0, 11);
    const CacheFixture fixture;
    auto store = fixture.open();
    const std::vector<std::uint8_t> payload(Sector::DataSize + 3, 71);
    const auto owner = store.create({payload, CompressionType::None});
    constexpr auto tailSector = 2;
    fs::resize_file(fixture.dataPath, tailSector * Sector::TotalSize + Sector::HeaderSize + 3 + extraBytes);
    const auto original = readBytes(fixture.dataPath);

    SECTION("Creation preserves the owner") {
        const auto added = store.create({OriginalPayload, CompressionType::None}, policy);
        CHECK(added == owner + 1);
        CHECK(store.get(added).entry().firstSector == tailSector + 1);
        CHECK(store.get(added).decodedBytes() == OriginalPayload);
        CHECK(store.get(owner).decodedBytes() == payload);
    }
    SECTION("Replacing the owner preserves its original DAT bytes") {
        store.update(owner, {OriginalPayload, CompressionType::None});
        CHECK(store.get(owner).entry().firstSector == tailSector + 1);
        CHECK(store.get(owner).decodedBytes() == OriginalPayload);
    }
    const auto data = readBytes(fixture.dataPath);
    REQUIRE(data.size() == (tailSector + 2) * Sector::TotalSize);
    CHECK(std::ranges::equal(original, std::span(data).first(original.size())));
}

TEST_CASE("A store extends a short DAT tail owned by another index", "[short-dat-tail]") {
    const CacheFixture fixture;
    auto maps = fixture.cache().open(IndexId::Maps);
    auto models = fixture.cache().open(IndexId::Models);
    const auto map = maps.create({OriginalPayload, CompressionType::None});
    const std::vector<std::uint8_t> payload(Sector::DataSize + 3, 82);
    const auto owner = models.create({payload, CompressionType::None});
    constexpr auto tailSector = 3;
    fs::resize_file(fixture.dataPath, tailSector * Sector::TotalSize + Sector::HeaderSize + 3);
    const auto original = readBytes(fixture.dataPath);
    const auto ownerIndex = readBytes(fixture.indexPath);
    const std::vector<std::uint8_t> replacement{17, 23};

    SECTION("Append allocates a new file ID") {
        const auto added = maps.create({replacement, CompressionType::None}, FileIdAllocationPolicy::Append);
        CHECK(added == map + 1);
        CHECK(maps.get(added).entry().firstSector == tailSector + 1);
        CHECK(maps.get(added).decodedBytes() == replacement);
        CHECK(maps.get(map).decodedBytes() == OriginalPayload);
    }
    SECTION("Replacement preserves the file ID") {
        maps.update(map, {replacement, CompressionType::None});
        CHECK(maps.get(map).entry().firstSector == tailSector + 1);
        CHECK(maps.get(map).decodedBytes() == replacement);
        CHECK(maps.count() == 1);
    }

    const auto data = readBytes(fixture.dataPath);
    REQUIRE(data.size() == (tailSector + 2) * Sector::TotalSize);
    CHECK(std::ranges::equal(original, std::span(data).first(original.size())));
    CHECK(readBytes(fixture.indexPath) == ownerIndex);
    CHECK(models.get(owner).decodedBytes() == payload);
}

TEST_CASE("Invalid short DAT tails reject writes without changing any cache bytes", "[short-dat-tail]") {
    const CacheFixture fixture;
    const auto cache = fixture.cache();
    auto maps = cache.open(IndexId::Maps);
    auto models = cache.open(IndexId::Models);
    REQUIRE(maps.create({OriginalPayload, CompressionType::None}) == 0);
    REQUIRE(models.create({std::vector<std::uint8_t>(Sector::DataSize + 3, 82), CompressionType::None}) == 0);
    constexpr auto tailSector = 3;
    constexpr auto tailOffset = tailSector * Sector::TotalSize;
    ByteWriter dat(readBytes(fixture.dataPath));
    dat.resize(tailOffset + Sector::HeaderSize + 3);

    SECTION("A declared payload byte is missing") {
        dat.resize(dat.size() - 1);
    }
    SECTION("The DAT tail header is truncated") {
        dat.resize(tailOffset + Sector::HeaderSize - 1);
    }
    SECTION("The reserved DAT sector is truncated") {
        dat.resize(Sector::HeaderSize);
    }
    SECTION("The header names a file with no IDX entry") {
        dat.setU16(tailOffset, 1);
    }
    SECTION("The header names an invalid index ID") {
        dat.setU8(tailOffset + Sector::HeaderSize - 1, 6);
    }
    SECTION("The owning IDX entry is truncated") {
        fs::resize_file(fixture.indexPath, EntrySize - 1);
    }
    SECTION("The owning chain ends too early") {
        dat.setU24(2 * Sector::TotalSize + 4, 0);
    }
    SECTION("The tail has the wrong chunk ID") {
        dat.setU16(tailOffset + 2, 2);
    }
    SECTION("The tail continues past the indexed payload") {
        dat.setU24(tailOffset + 4, tailSector + 1);
    }
    SECTION("The owner's valid chain ends in a different sector") {
        dat.setU16(tailOffset + 2, 0);
        dat.setU8(tailOffset + Sector::HeaderSize - 1, static_cast<std::uint8_t>(IndexId::Maps) + 1);
    }
    SECTION("A second IDX entry starts at the tail") {
        fixture.writeIndex({{3, tailSector}}, IndexId::Midi);
    }
    SECTION("A second IDX entry links to the tail from an earlier sector") {
        fixture.writeIndex({{Sector::DataSize + 3, 1}}, IndexId::Maps);
        dat.setU24(Sector::TotalSize + 4, tailSector);
    }

    {
        std::ofstream stream(fixture.dataPath, std::ios::binary | std::ios::trunc);
        stream.write(reinterpret_cast<const char*>(dat.data().data()), dat.size());
        stream.close();
        REQUIRE(stream.good());
    }
    std::vector<std::vector<std::uint8_t>> originalIndexes;
    for (const auto& index : cache.list()) {
        originalIndexes.push_back(readBytes(index.path));
    }

    const auto checkCache = [&] {
        CHECK(readBytes(fixture.dataPath) == dat.data());
        for (std::size_t i = 0; i < cache.list().size(); ++i) {
            CHECK(readBytes(cache.list()[i].path) == originalIndexes[i]);
        }
    };
    CHECK_THROWS_AS(maps.create({OriginalPayload, CompressionType::None}, FileIdAllocationPolicy::Append),
                    std::runtime_error);
    checkCache();
    CHECK_THROWS_AS(maps.update(0, {OriginalPayload, CompressionType::None}), std::runtime_error);
    checkCache();
}

TEST_CASE("Storage rolls back an isolated multi-record copy when installed readback fails", "[cache]") {
    const CacheFixture fixture;
    const auto cache = fixture.cache();
    const auto root = cache.rootPath();
    REQUIRE(std::ofstream(root / ".asset-pipeline-copy"));
    auto models = cache.open(IndexId::Models);
    auto config = cache.open(IndexId::Config);
    const auto model = models.create({{1}, CompressionType::None});
    const auto metadata = config.create({{2}, CompressionType::None});
    const auto dataBefore = readBytes(fixture.dataPath);
    std::vector<std::vector<std::uint8_t>> indexesBefore;
    for (const auto& index : cache.list()) {
        indexesBefore.push_back(readBytes(index.path));
    }
    const std::array indexes{IndexId::Models, IndexId::Config};
    unsigned verification = 0;
    const auto edit = [&] {
        cache.editStagingCopy(indexes, [&](const Cache& stage) {
            stage.open(IndexId::Models).update(model, {{3}, CompressionType::None});
            stage.open(IndexId::Config).update(metadata, {{4}, CompressionType::None});
        }, [&](const Cache& candidate) {
            CHECK(candidate.open(IndexId::Models).get(model).storedBytes() == std::vector<std::uint8_t>{3});
            CHECK(candidate.open(IndexId::Config).get(metadata).storedBytes() == std::vector<std::uint8_t>{4});
            if (++verification == 2) {
                throw std::runtime_error("Injected verification failure");
            }
        });
    };
    CHECK_THROWS_WITH(edit(), "Injected verification failure");
    CHECK(verification == 2);
    CHECK(readBytes(fixture.dataPath) == dataBefore);
    for (std::size_t i = 0; i < indexesBefore.size(); ++i) {
        CHECK(readBytes(cache.list()[i].path) == indexesBefore[i]);
    }
    CHECK_FALSE(fs::exists(root / ".cache-publication"));
}
