#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <stdexcept>

#include "binary/ByteWriter.h"
#include "cache/Sector.h"
#include "cache/Store.h"

namespace {

namespace fs = std::filesystem;
using eld::binary::ByteWriter;
using eld::binary::CompressionType;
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
        indexPath = root / "main_file_cache.idx1";
        REQUIRE(std::ofstream(dataPath, std::ios::binary).is_open());
        REQUIRE(std::ofstream(indexPath, std::ios::binary).is_open());
    }

    ~CacheFixture() {
        std::error_code error;
        fs::remove_all(root, error);
    }

    Store open() const {
        return Store(dataPath, {IndexId::Models, indexPath});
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

    SECTION("Partial index entry") {
        fs::resize_file(fixture.indexPath, EntrySize - 1);
    }
    SECTION("Index exceeds the native ID range") {
        fs::resize_file(fixture.indexPath, (std::size_t{MaximumFileId} + 2) * EntrySize);
    }
    SECTION("Occupied entry has no first sector") {
        const char malformedEntry[] = {0, 0, 1, 0, 0, 0};
        std::ofstream index(fixture.indexPath, std::ios::binary);
        index.write(malformedEntry, sizeof(malformedEntry));
    }

    const auto originalIndex = readBytes(fixture.indexPath);
    CHECK_THROWS_AS(store.create({OriginalPayload, CompressionType::None}, policy), std::runtime_error);
    CHECK(readBytes(fixture.indexPath) == originalIndex);
    CHECK(fs::file_size(fixture.dataPath) == 0);
}
