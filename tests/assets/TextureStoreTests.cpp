#include <algorithm>
#include <array>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <span>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "archive/ArchiveHashes.h"
#include "archive/ArchiveReader.h"
#include "archive/ArchiveWriter.h"
#include "cache/Cache.h"
#include "texture/TextureLibrary.h"
#include "image/sprite/SpriteStore.h"
#include "image/IndexedImageEncoder.h"
#include "image/IndexedImageDecoder.h"
#include "image/texture/TextureStore.h"

namespace {

namespace fs = std::filesystem;
using eld::archive::Archive;
using eld::archive::ArchiveCompression;
using eld::archive::ArchiveReader;
using eld::archive::ArchiveWriter;
using eld::archive::hashName;
using eld::binary::CompressionType;
using eld::cache::Cache;
using eld::cache::IndexId;
using namespace eld::assets::image;

constexpr std::array CacheFiles{"main_file_cache.dat", "main_file_cache.idx0", "main_file_cache.idx1",
                                "main_file_cache.idx2", "main_file_cache.idx3", "main_file_cache.idx4"};
constexpr std::uint16_t ArchiveId = 6;

IndexedImage image(std::uint32_t rgb, std::uint8_t first = 1) {
    return {32, 32, {0, rgb}, {{0, 0, 32, 32, PixelOrder::RowMajor, std::vector<std::uint8_t>(1024, first)}}};
}

struct TextureFixture {
    fs::path root;

    TextureFixture() {
        auto pattern = (fs::temp_directory_path() / "eldoria-textures-XXXXXX").string();
        const auto* path = ::mkdtemp(pattern.data());
        REQUIRE(path);
        root = path;
        for (const auto* file : CacheFiles) {
            REQUIRE(std::ofstream(root / file, std::ios::binary));
        }
        REQUIRE(config().create({{9, 8, 7}, CompressionType::None}) == 0);
        for (std::uint16_t id = 1; id <= ArchiveId; ++id) {
            REQUIRE(config().create({{9}, CompressionType::None}) == id);
        }
    }

    ~TextureFixture() {
        std::error_code error;
        fs::remove_all(root, error);
    }

    Cache cache() const { return Cache(root); }
    eld::cache::Store config() const { return cache().open(IndexId::Config); }

    void install(ArchiveCompression inner, CompressionType outer,
                 std::string_view id = "8.dat", std::size_t indexSize = 0) const {
        auto initial = IndexedImageEncoder{}.encode(image(0x124865));
        initial.index.resize(std::max(initial.index.size(), indexSize));
        ArchiveWriter writer({
            {hashName("unrelated"), std::vector<std::uint8_t>(1024, 14)},
            {hashName("index.dat"), initial.index},
            {hashName(id), initial.data},
            {hashName("unrelated"), std::vector<std::uint8_t>(2048, 29)},
            {hashName(id), {5, 9, 1}},
            {hashName("2.dat"), initial.data},
        });
        config().update(ArchiveId, {writer.serialize(inner), outer});
    }

    auto snapshot() const {
        std::vector<std::vector<char>> bytes;
        for (const auto* file : CacheFiles) {
            std::ifstream input(root / file, std::ios::binary);
            REQUIRE(input);
            bytes.emplace_back(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
        }
        return bytes;
    }
};

std::span<const std::uint8_t> stored(const Archive& archive, std::uint16_t id) {
    const auto& range = archive.get(id).data;
    return std::span(archive.payload()).subspan(range.offset, range.size);
}

void checkPreservation(const Archive& before, const Archive& after, std::optional<std::uint16_t> changed) {
    CHECK(after.header().compressed() == before.header().compressed());
    for (const auto& member : before.list()) {
        CAPTURE(member.id);
        const auto& result = after.get(member.id);
        CHECK(result.nameHash == member.nameHash);
        CHECK(result.id == member.id);
        CHECK(result.compressed() == member.compressed());
        if (member.id != before.get("index.dat").id && member.id != changed) {
            CHECK(result.payload == member.payload);
            CHECK(std::ranges::equal(stored(before, member.id), stored(after, member.id)));
        }
    }
}

}

TEST_CASE("TextureStore publishes, cold-reads and preserves image and unrelated archive records",
          "[native-image][texture-store]") {
    const auto inner = GENERATE(ArchiveCompression::None, ArchiveCompression::WholeBzip2,
                                ArchiveCompression::MemberBzip2);
    const auto outer = GENERATE(CompressionType::None, CompressionType::Gzip, CompressionType::Bzip2);
    const TextureFixture fixture;
    fixture.install(inner, outer);
    const auto config = fixture.config();
    const auto neighbor = config.get(0).storedBytes();
    const auto originalChain = config.get(ArchiveId).entry();
    const auto before = fixture.snapshot();
    const ArchiveReader reader;
    const auto archive = reader.read(config, ArchiveId);
    TextureStore store(fixture.cache());
    eld::graphics::TextureLibrary library(store);
    REQUIRE(store.listIds() == std::vector<TextureId>{2, 8});
    CHECK(store.count() == 2);
    CHECK_FALSE(store.find(3));
    CHECK_THROWS_AS(store.read(3), std::out_of_range);
    const auto native = store.read(8);
    const auto runtime = library.get(8);

    const auto first = image(0x11ff22);
    REQUIRE(store.create(first) == 9);
    CHECK(store.read(8) == native);
    CHECK(library.get(8) == runtime);
    CHECK(*store.read(9) == first);
    const auto firstRuntime = library.get(9);
    CHECK(firstRuntime->rgba[0] == 0x11);
    CHECK(*TextureStore(fixture.cache()).read(9) == first);
    const auto created = reader.read(fixture.config(), ArchiveId);
    REQUIRE(created.count() == archive.count() + 1);
    CHECK(created.list().back().nameHash == hashName("9.dat"));
    CHECK(created.list().back().compressed() == (inner == ArchiveCompression::MemberBzip2));
    checkPreservation(archive, created, {});
    const auto& previousIndex = archive.get("index.dat").payload;
    REQUIRE(created.get("index.dat").payload.size() > previousIndex.size());
    CHECK(std::ranges::equal(std::span(created.get("index.dat").payload).first(previousIndex.size()),
                             previousIndex));

    const auto second = image(0xf12345);
    store.update(9, second);
    CHECK(*store.read(9) == second);
    CHECK(*TextureStore(fixture.cache()).read(9) == second);
    CHECK(store.read(8) == native);
    CHECK(library.get(8) == runtime);
    CHECK(library.get(9) != firstRuntime);
    CHECK(library.get(9)->rgba[0] == 0xf1);
    CHECK(firstRuntime->rgba[0] == 0x11);
    const auto updated = reader.read(fixture.config(), ArchiveId);
    REQUIRE(updated.count() == created.count());
    checkPreservation(created, updated, created.get("9.dat").id);
    CHECK(IndexedImageDecoder{}.decode(updated.get("9.dat").payload, updated.get("index.dat").payload) == second);

    auto samePalette = second;
    samePalette.frames[0].indices[4] = 0;
    store.update(9, samePalette);
    const auto reused = reader.read(fixture.config(), ArchiveId);
    CHECK(reused.get("index.dat").payload == updated.get("index.dat").payload);
    const auto indexId = updated.get("index.dat").id;
    CHECK(std::ranges::equal(stored(reused, indexId), stored(updated, indexId)));

    const auto after = fixture.snapshot();
    CHECK(std::ranges::equal(std::span(after[0]).first(before[0].size()), before[0]));
    CHECK(std::ranges::equal(std::span(after).subspan(2), std::span(before).subspan(2)));
    CHECK(std::ranges::equal(std::span(after[1]).first(ArchiveId * 6), std::span(before[1]).first(ArchiveId * 6)));
    CHECK(fixture.config().get(0).storedBytes() == neighbor);
    CHECK(fixture.config().get(ArchiveId).entry().firstSector != originalChain.firstSector);
    CHECK(reader.wrapperCompression(fixture.config().get(ArchiveId)) == outer);
}

TEST_CASE("TextureStore rejects invalid images, missing IDs and index exhaustion before cache mutation",
          "[native-image][texture-store]") {
    const TextureFixture fixture;
    const auto unlimited = TextureId{65535};
    SECTION("invalid input and unknown ID") {
        fixture.install(ArchiveCompression::None, CompressionType::None);
        TextureStore store(fixture.cache());
        const auto before = fixture.snapshot();
        CHECK_THROWS_AS(store.create({}), std::invalid_argument);
        CHECK_THROWS_AS(store.update(8, {}), std::invalid_argument);
        CHECK_THROWS(store.update(4, image(1)));
        CHECK(fixture.snapshot() == before);
    }
    SECTION("unaddressable shared metadata") {
        fixture.install(ArchiveCompression::None, CompressionType::None, "8.dat", 65536);
        TextureStore store(fixture.cache());
        const auto before = fixture.snapshot();
        CHECK_THROWS_AS(store.create(image(4)), std::length_error);
        CHECK_THROWS_AS(store.update(8, image(4)), std::length_error);
        CHECK(fixture.snapshot() == before);
        auto pixelsOnly = *store.read(8);
        pixelsOnly.frames[0].indices[0] = 0;
        store.update(8, pixelsOnly);
        CHECK(*TextureStore(fixture.cache()).read(8) == pixelsOnly);
    }
    SECTION("highest addressable texture ID and metadata offset") {
        fixture.install(ArchiveCompression::None, CompressionType::None, "65534.dat", 65535);
        TextureStore store(fixture.cache());
        CHECK(store.create(image(4)) == unlimited);
        CHECK(*TextureStore(fixture.cache()).read(unlimited) == image(4));
        const auto before = fixture.snapshot();
        CHECK_THROWS_AS(store.create(image(5)), std::length_error);
        CHECK(fixture.snapshot() == before);
    }
}

TEST_CASE("SpriteStore publishes shared-index groups without changing title or duplicate members",
          "[native-image][sprites]") {
    const auto outer = GENERATE(CompressionType::None, CompressionType::Gzip, CompressionType::Bzip2);
    const auto inner = GENERATE(ArchiveCompression::None, ArchiveCompression::WholeBzip2,
                                ArchiveCompression::MemberBzip2);
    const TextureFixture fixture;
    auto first = image(0x3f1248);
    first.frames.push_back({2, 3, 2, 2, PixelOrder::ColumnMajor, {0, 1, 1, 0}});
    const auto payload = IndexedImageEncoder{}.encode(first);
    const ArchiveWriter writer({
        {hashName("title.dat"), std::vector<std::uint8_t>(128, 1)},
        {hashName("logo.dat"), payload.data},
        {hashName("index.dat"), payload.index},
        {hashName("logo.dat"), payload.data},
        {hashName("q8_full.dat"), std::vector<std::uint8_t>(128, 5)},
    });
    fixture.config().update(1, {writer.serialize(inner), outer});
    const ArchiveReader reader;
    const auto original = reader.read(fixture.config(), 1);
    SpriteStore sprites(fixture.cache(), SpriteArchive::Title);
    REQUIRE(sprites.read("logo.dat")->indexed == first);
    CHECK(sprites.listFrameIds(1) == std::vector<std::uint16_t>{0, 1});
    CHECK(sprites.find(3)->indexed == first);
    CHECK_FALSE(sprites.find(0));
    CHECK_FALSE(sprites.find("q8_full.dat"));

    const auto before = fixture.snapshot();
    auto invalid = first;
    invalid.frames.back().indices[1] = 2;
    CHECK_THROWS_AS(sprites.create("bad.dat", {invalid}), std::invalid_argument);
    CHECK_THROWS_AS(sprites.update(1, {invalid}), std::invalid_argument);
    CHECK_THROWS_AS(sprites.create("logo.dat", {first}), std::invalid_argument);
    CHECK_THROWS_AS(sprites.update(0, {first}), std::invalid_argument);
    CHECK_THROWS_AS(sprites.update(4, {first}), std::invalid_argument);
    CHECK_THROWS_AS(sprites.update(6, {first}), std::out_of_range);
    CHECK(fixture.snapshot() == before);

    SpriteGroup replacement{image(0xf122cc)};
    const auto id = sprites.create("new.dat", replacement);
    REQUIRE(id == 5);
    REQUIRE(sprites.find(id));
    CHECK(*sprites.find(id) == replacement);
    CHECK(*SpriteStore(fixture.cache(), SpriteArchive::Title).find(id) == replacement);
    const auto appended = reader.read(fixture.config(), 1);
    CHECK(appended.get(id).compressed() == (inner == ArchiveCompression::MemberBzip2));
    checkPreservation(original, appended, {});

    SpriteStore stale(fixture.cache(), SpriteArchive::Title);
    const auto held = stale.read(3);
    sprites.update(3, replacement);
    CHECK(*sprites.find(3) == replacement);
    CHECK(sprites.read("logo.dat")->indexed == first);
    const auto revised = reader.read(fixture.config(), 1);
    checkPreservation(appended, revised, 3);
    CHECK(IndexedImageDecoder{}.decode(revised.get(3).payload, revised.get("index.dat").payload) == replacement.indexed);
    CHECK(reader.wrapperCompression(fixture.config().get(1)) == outer);

    const auto afterUpdate = fixture.snapshot();
    CHECK_THROWS_AS(stale.update(3, {first}, held.get()), eld::cache::WriteConflict);
    CHECK(fixture.snapshot() == afterUpdate);
    CHECK(stale.read(3) == held);
    stale.refresh();
    CHECK(*stale.read(3) == replacement);
    CHECK(held->indexed == first);

    auto pixelsOnly = replacement;
    pixelsOnly.indexed.frames[0].indices[0] = 0;
    sprites.update(3, pixelsOnly);
    const auto reused = reader.read(fixture.config(), 1);
    CHECK(reused.get("index.dat").payload == revised.get("index.dat").payload);
    const auto indexId = revised.get("index.dat").id;
    CHECK(std::ranges::equal(stored(reused, indexId), stored(revised, indexId)));
    CHECK(*SpriteStore(fixture.cache(), SpriteArchive::Title).read(3) == pixelsOnly);

    const auto after = fixture.snapshot();
    CHECK(std::ranges::equal(std::span(after.front()).first(before.front().size()), before.front()));
    CHECK(std::ranges::equal(std::span(after).subspan(2), std::span(before).subspan(2)));
    CHECK(std::ranges::equal(std::span(after[1]).first(6), std::span(before[1]).first(6)));
    CHECK(std::ranges::equal(std::span(after[1]).subspan(12), std::span(before[1]).subspan(12)));
}
