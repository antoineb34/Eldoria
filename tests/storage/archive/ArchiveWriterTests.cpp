#include <array>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "archive/ArchiveHashes.h"
#include "archive/ArchiveReader.h"
#include "archive/ArchiveWriter.h"
#include "binary/Compression.h"
#include "cache/Store.h"

namespace {

namespace fs = std::filesystem;

using Bytes = std::vector<std::uint8_t>;
using eld::archive::ArchiveCompression;
using eld::archive::ArchiveMember;
using eld::archive::ArchiveReader;
using eld::archive::ArchiveWriter;
using eld::archive::hashName;
using eld::binary::CompressionType;

constexpr std::array Modes{
    ArchiveCompression::None, ArchiveCompression::WholeBzip2, ArchiveCompression::MemberBzip2
};

class TemporaryStore {
public:
    TemporaryStore() {
        auto pattern = (fs::temp_directory_path() / "eldoria-archive-test-XXXXXX").string();
        const char* created = ::mkdtemp(pattern.data());
        REQUIRE(created);
        root_ = created;
        std::ofstream(root_ / "dat").exceptions(std::ios::failbit);
        std::ofstream(root_ / "idx0").exceptions(std::ios::failbit);
    }

    ~TemporaryStore() {
        std::error_code ignored;
        fs::remove_all(root_, ignored);
    }

    eld::cache::Store open() const {
        return {root_ / "dat", {eld::cache::IndexId::Config, root_ / "idx0"}};
    }

private:
    fs::path root_;
};

}

TEST_CASE("Archive writer matches the native raw format", "[archive]") {
    const ArchiveWriter writer({{0xfedcba98, {11, 22, 33}}});
    REQUIRE(writer.serialize() == Bytes{
        0, 0, 15, 0, 0, 15,
        0, 1, 0xfe, 0xdc, 0xba, 0x98, 0, 0, 3, 0, 0, 3, 11, 22, 33
    });

    const ArchiveWriter empty;
    REQUIRE(empty.serialize() == Bytes{0, 0, 2, 0, 0, 2, 0, 0});
    for (const auto mode : Modes) {
        CHECK(ArchiveReader{}.parseOrThrow(empty.serialize(mode)).count() == 0);
    }
}

TEST_CASE("Archive writer edits table positions without losing duplicate hashes", "[archive]") {
    constexpr auto DuplicateHash = hashName("member");
    constexpr std::uint32_t UnknownHash = 0xffffffff;
    const ArchiveWriter base({{DuplicateHash, {1}}, {UnknownHash, {2}}, {DuplicateHash, {3}}});
    ArchiveWriter writer(ArchiveReader{}.parseOrThrow(base.serialize()));
    REQUIRE(writer.add({0, {4}}) == 3);
    writer.replace(2, {5, 6});
    writer.remove(0);
    REQUIRE_THROWS_AS(writer.replace(3, {}), std::out_of_range);
    REQUIRE_THROWS_AS(writer.remove(65536), std::out_of_range);

    const auto result = ArchiveReader{}.parseOrThrow(writer.serialize());
    REQUIRE(result.count() == 3);
    CHECK(result.get(0).nameHash == UnknownHash);
    CHECK(result.get(0).payload == Bytes{2});
    CHECK(result.get("member").id == 1);
    CHECK(result.get(1).payload == Bytes{5, 6});
    CHECK(result.get(2).nameHash == 0);
    CHECK(result.get(2).payload == Bytes{4});

    const auto original = ArchiveReader{}.parseOrThrow(base.serialize());
    CHECK(original.get("member").id == 0);
    CHECK(original.get(2).nameHash == DuplicateHash);
    CHECK(original.get(2).payload == Bytes{3});
}

TEST_CASE("Archive writer emits native Bzip2 streams", "[archive]") {
    const Bytes first(1024, 0xa5);
    const ArchiveWriter writer({{0x10, first}, {0x30, {}}, {0x20, {1, 2, 3}}});
    for (const auto mode : Modes) {
        CAPTURE(static_cast<int>(mode));
        const auto bytes = writer.serialize(mode);
        const auto archive = ArchiveReader{}.parseOrThrow(bytes);
        REQUIRE(archive.count() == 3);
        CHECK(archive.get(0).payload == first);
        CHECK(archive.get(1).payload.empty());
        CHECK(archive.get(2).payload == Bytes{1, 2, 3});
        CHECK(archive.get(2).nameHash == 0x20);
        CHECK(archive.getHeader().compressed() == (mode == ArchiveCompression::WholeBzip2));

        if (mode == ArchiveCompression::WholeBzip2) {
            const Bytes stream(bytes.begin() + 6, bytes.end());
            REQUIRE(stream[0] == 0x31);
            REQUIRE(eld::binary::decompress(stream, CompressionType::Bzip2) == archive.getPayload());
        }
        for (const auto& file : archive.list()) {
            CHECK(file.compressed() == (mode == ArchiveCompression::MemberBzip2));
            if (file.compressed()) {
                const auto& body = archive.getPayload();
                const Bytes stream(body.begin() + file.data.offset, body.begin() + file.data.end());
                REQUIRE((stream[0] == 0x31 || stream[0] == 0x17));
                REQUIRE(eld::binary::decompress(stream, CompressionType::Bzip2) == file.payload);
            }
        }
    }

    const ArchiveWriter equalSizes({{0, Bytes(35, 'A')}});
    REQUIRE_THROWS_AS(equalSizes.serialize(ArchiveCompression::MemberBzip2), std::runtime_error);
}

TEST_CASE("Archive writer validates native counts and sizes before narrowing", "[archive]") {
    constexpr std::size_t MaxCount = 0xffff;
    constexpr std::size_t MaxSize = 0xffffff;

    SECTION("16-bit count and implicit IDs") {
        ArchiveWriter writer(std::vector<ArchiveMember>(MaxCount, {1, {}}));
        REQUIRE_THROWS_AS(writer.add({1, {}}), std::length_error);
        const auto archive = ArchiveReader{}.parseOrThrow(writer.serialize());
        REQUIRE(archive.count() == MaxCount);
        CHECK(archive.get(MaxCount - 1).id == MaxCount - 1);
        REQUIRE_THROWS_AS(
            ArchiveWriter(std::vector<ArchiveMember>(MaxCount + 1, {1, {}})), std::length_error
        );
    }

    SECTION("24-bit member and decoded body sizes") {
        ArchiveWriter writer({{1, Bytes(MaxSize - 12)}});
        const auto outer = ArchiveReader{}.parseOrThrow(writer.serialize(ArchiveCompression::WholeBzip2));
        CHECK(outer.getHeader().uncompressedSize == MaxSize);
        REQUIRE_THROWS_AS(writer.serialize(), std::length_error);
        REQUIRE_THROWS_AS(writer.add({2, Bytes(MaxSize + 1)}), std::length_error);
        REQUIRE_THROWS_AS(writer.replace(0, Bytes(MaxSize + 1)), std::length_error);

        writer.replace(0, Bytes(MaxSize));
        REQUIRE_THROWS_AS(writer.serialize(ArchiveCompression::WholeBzip2), std::length_error);
        const auto members = ArchiveReader{}.parseOrThrow(writer.serialize(ArchiveCompression::MemberBzip2));
        CHECK(members.get(0).payload.size() == MaxSize);
    }

    SECTION("24-bit cache file size includes the archive header") {
        ArchiveWriter writer({{1, Bytes(MaxSize - 18)}});
        REQUIRE(writer.serialize().size() == MaxSize);
        REQUIRE(writer.add({2, {}}) == 1);
        REQUIRE_THROWS_AS(writer.serialize(), std::length_error);
    }
}

TEST_CASE("Archive writer bytes can be created and updated through Store", "[archive]") {
    const TemporaryStore fixture;
    auto store = fixture.open();
    ArchiveWriter writer({{1, Bytes(1040, 7)}, {2, Bytes(200, 8)}});
    const auto archiveId = store.create({writer.serialize(), CompressionType::None});
    REQUIRE(eld::archive::load(store, archiveId).get(0).payload == Bytes(1040, 7));

    writer.replace(0, {9});
    for (const auto mode : Modes) {
        store.update(archiveId, {writer.serialize(mode), CompressionType::None});
        REQUIRE(eld::archive::load(store, archiveId).get(0).payload == Bytes{9});
        CHECK(eld::archive::load(store, archiveId).get(1).payload == Bytes(200, 8));
    }

    // The native decoded body size begins with the Gzip magic bytes.
    writer.remove(1);
    writer.replace(0, Bytes(0x1f8b00 - 12, 18));
    store.update(archiveId, {writer.serialize(ArchiveCompression::WholeBzip2), CompressionType::None});
    REQUIRE(store.get(archiveId).getCompressionType() == CompressionType::Gzip);
    REQUIRE(eld::archive::load(store, archiveId).get(0).payload == Bytes(0x1f8b00 - 12, 18));

    const auto wrappedId = store.create({ArchiveWriter{}.serialize(), CompressionType::Gzip});
    CHECK(eld::archive::load(store, wrappedId).count() == 0);
}
