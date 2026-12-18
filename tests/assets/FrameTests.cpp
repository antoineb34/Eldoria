#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <span>
#include <stdexcept>
#include <future>
#include <vector>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include "animation/FrameDecoder.h"
#include "animation/FrameEncoder.h"
#include "animation/FrameStore.h"
#include "archive/ArchiveHashes.h"
#include "archive/ArchiveReader.h"
#include "archive/ArchiveWriter.h"
#include "binary/ByteReader.h"

namespace {

using namespace eld::assets::animation;
using eld::archive::ArchiveReader;
using eld::archive::ArchiveWriter;
using eld::archive::hashName;
using eld::binary::ByteReader;
using eld::binary::CompressionType;
using eld::cache::Cache;
using eld::cache::IndexId;
using Bytes = std::vector<std::uint8_t>;

Bytes checkRoundTrip(const FrameSet& source, FrameEncoder encoder, FrameDecoder decoder) {
    const auto bytes = encoder.encode(source);
    eld::binary::BinaryLayout layout;
    const auto decoded = decoder.decode(bytes, &layout);
    REQUIRE(layout.covers(bytes.size()));
    REQUIRE_FALSE(layout.sections().empty());
    CHECK(layout.sections().back().size == 8);
    CHECK(source == decoded);
    CHECK(encoder.encode(decoded) == bytes);
    return bytes;
}

class TemporaryCache {
public:
    TemporaryCache() {
        auto pattern = (std::filesystem::temp_directory_path() / "eldoria-frames-XXXXXX").string();
        const auto* path = ::mkdtemp(pattern.data());
        REQUIRE(path);
        root = path;
        REQUIRE(std::ofstream(root / "main_file_cache.dat").is_open());
        for (int index = 0; index < 5; ++index) {
            REQUIRE(std::ofstream(root / ("main_file_cache.idx" + std::to_string(index))).is_open());
        }
    }

    ~TemporaryCache() {
        std::error_code ignored;
        std::filesystem::remove_all(root, ignored);
    }

    Bytes bytes(std::string_view name) const {
        std::ifstream input(root / name, std::ios::binary);
        REQUIRE(input.is_open());
        return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
    }

    std::filesystem::path root;
};

FrameSet setWith(std::uint16_t id) {
    return {{{{TransformType::Translate, {0}}}}, {{id, 3, {{0, 5, 0, 0}}}}};
}

}

TEST_CASE("FrameEncoder preserves frame order, delays, skeleton and every transform type", "[animation-codec]") {
    const FrameSet source{
        .skeleton = {{{TransformType::Pivot, {255, 0, 255}}, {TransformType::Translate, {}},
                     {TransformType::Rotate, {8}}, {TransformType::Scale, {9, 7}},
                     {TransformType::Unknown4, {}}, {TransformType::Alpha, {1}},
                     {TransformType::Pivot, {0}}}},
        .frames = {
            {65535, 255, {{0, 0, 0, 0}, {1, -16384, 63, 0}, {2, 64, -64, -65},
                          {3, 128, 0, 16383}, {4, 0, 0, 255}, {5, -7, 0, 0}}},
            {12, 0, {{3, 128, 128, 128}, {6, 0, 5, 0}}},
            {0, 0, {}}
        }
    };
    const auto bytes = checkRoundTrip(source, FrameEncoder{}, FrameDecoder{});
    CHECK_FALSE(bytes.empty());
    CHECK(checkRoundTrip(FrameSet{}, FrameEncoder{}, FrameDecoder{}) == Bytes(11, 0));
}

TEST_CASE("FrameEncoder canonicalizes omitted slots and keeps explicit default transforms", "[animation-codec]") {
    const Bytes native{
        0, 1,                 // Frame count
        0x12, 0x34, 3,        // Frame ID and declared slot count
        7, 4, 0,              // Explicit pivot axes, scale Z, omitted alpha
        0xc0, 0, 64, 64, 0xc0, 0x80,
        255,                  // Delay
        3, 0, 3, 5, 1, 255, 0, 0,
        0, 3, 0, 3, 0, 6, 0, 1
    };
    eld::binary::BinaryLayout layout;
    const auto source = FrameDecoder{}.decode(native, &layout);

    REQUIRE(layout.covers(native.size()));
    REQUIRE(layout.sections().size() == 7);

    const std::vector<std::size_t> offsets{0, 2, 5, 8, 14, 15, 23};
    const std::vector<std::size_t> sizes{2, 3, 3, 6, 1, 8, 8};

    for (std::size_t i = 0; i < offsets.size(); ++i) {
        CHECK(layout.sections()[i].offset == offsets[i]);
        CHECK(layout.sections()[i].size == sizes[i]);
    }
    const Bytes canonical{
        0, 1, 0x12, 0x34, 2,
        1, 1, 64, 0xc0, 0x80,
        255, 3, 0, 3, 5, 1, 255, 0, 0,
        0, 3, 0, 2, 0, 3, 0, 1
    };
    CHECK(checkRoundTrip(source, FrameEncoder{}, FrameDecoder{}) == canonical);
}

TEST_CASE("FrameEncoder enforces all native stream lengths", "[animation-codec]") {
    FrameSet source;
    const FrameEncoder encoder;
    const FrameDecoder decoder;
    SECTION("frame header width") {
        source.frames.resize(65535 / 3);
        for (std::size_t i = 0; i < source.frames.size(); ++i) {
            source.frames[i].id = static_cast<std::uint16_t>(i);
        }
        const auto bytes = checkRoundTrip(source, encoder, decoder);
        ByteReader footer(std::span<const std::uint8_t>(bytes).last(8));
        CHECK(footer.readU16() == 65535);
        source.frames.push_back({65535, 0, {}});
    }
    SECTION("flag width and maximum skeleton and group counts") {
        source.skeleton.slots.resize(255);
        source.skeleton.slots.back().groups.resize(255, 255);
        for (std::uint16_t i = 0; i < 257; ++i) {
            source.frames.push_back({i, 0, {{254, 0, 0, 0}}});
        }
        const auto bytes = checkRoundTrip(source, encoder, decoder);
        ByteReader footer(std::span<const std::uint8_t>(bytes).last(6));
        CHECK(footer.readU16() == 65535);
        source.frames.push_back({257, 0, {{0, 0, 0, 0}}});
    }
    SECTION("value width") {
        source.skeleton.slots.resize(1);
        for (std::uint16_t i = 0; i < 10922; ++i) {
            source.frames.push_back({i, 0, {{0, 64, -65, 16383}}});
        }
        source.frames.push_back({10922, 0, {{0, 1, 2, 3}}});
        const auto bytes = checkRoundTrip(source, encoder, decoder);
        ByteReader footer(std::span<const std::uint8_t>(bytes).last(4));
        CHECK(footer.readU16() == 65535);
        source.frames.back().transforms.front().x = 64;
    }
    CHECK_THROWS_AS(encoder.encode(source), std::invalid_argument);
}

TEST_CASE("FrameEncoder rejects unrepresentable frame and skeleton data", "[animation-codec]") {
    FrameSet source{.skeleton = {{{TransformType::Pivot, {}}, {TransformType::Scale, {7}}}},
                         .frames = {{13, 0, {{0, 0, 0, 0}, {1, 128, 128, 128}}}}};
    SECTION("too many skeleton slots") { source.skeleton.slots.resize(256); }
    SECTION("too many groups in a slot") { source.skeleton.slots[1].groups.resize(256); }
    SECTION("unknown transform type") { source.skeleton.slots[1].type = static_cast<TransformType>(6); }
    SECTION("duplicate frame ID") { source.frames.push_back(source.frames.front()); }
    SECTION("missing skeleton slot") { source.frames[0].transforms[1].slot = 2; }
    SECTION("duplicate transform slot") { source.frames[0].transforms[1].slot = 0; }
    SECTION("reordered transform slots") { std::ranges::reverse(source.frames[0].transforms); }
    SECTION("negative signed-smart overflow") { source.frames[0].transforms[1].x = -16385; }
    SECTION("positive signed-smart overflow") { source.frames[0].transforms[1].z = 16384; }

    Bytes result{42};
    CHECK_THROWS_AS(result = FrameEncoder{}.encode(source), std::invalid_argument);
    CHECK(result == Bytes{42});
}

TEST_CASE("FrameDecoder rejects malformed flags, slots, IDs and byte boundaries", "[animation-codec]") {
    const auto source = setWith(5);
    auto bytes = FrameEncoder{}.encode(source);
    SECTION("invalid flags") { bytes[5] = 8; }
    SECTION("too many frame slots") { bytes[4] = 2; }
    SECTION("unknown transform type") { bytes[9] = 6; }
    SECTION("incorrect header length") { bytes[bytes.size() - 7] = 0; }
    SECTION("truncated payload") { bytes.pop_back(); }
    SECTION("repeated frame IDs") {
        auto two = source;
        two.frames.push_back({2, 0, {}});
        bytes = FrameEncoder{}.encode(two);
        bytes[6] = bytes[3];
    }
    CHECK_THROWS(FrameDecoder{}.decode(bytes));
}

TEST_CASE("FrameStore stages publication, preserves old owners and checks global identity", "[animation-store]") {
    const TemporaryCache temporary;
    const Cache cache(temporary.root);
    auto config = cache.open(IndexId::Config);
    for (std::uint16_t id = 0; id < 5; ++id) {
        REQUIRE(config.create({ArchiveWriter{}.serialize(), CompressionType::None}) == id);
    }
    const Bytes unrelated{1, 2, 3, 4};
    const ArchiveWriter metadata({{hashName("anim_index"), {}}, {hashName("anim_crc"), {}},
                                  {hashName("anim_version"), {}}, {hashName("midi_index"), unrelated}});
    REQUIRE(config.create({metadata.serialize(), CompressionType::None}) == 5);

    REQUIRE(std::ofstream(temporary.root / ".asset-pipeline-copy").is_open());
    auto draft = setWith(5);
    std::uint16_t file = 0;
    cache.editStaged([&](const Cache& stage) { file = FrameStore(stage).create(draft); }, [](const Cache&) {});
    REQUIRE(file == 0);
    FrameStore store(cache);
    const auto first = store.find(file);
    REQUIRE(first);
    CHECK(first == store.read(file));
    auto reference = store.findFrame(5);
    REQUIRE(reference);
    CHECK(&reference->frame() == &first->frames.front());
    CHECK(&reference->skeleton() == &first->skeleton);
    CHECK_FALSE(store.findFrame(0));
    CHECK(store.owningFrameSet(5) == file);
    CHECK_FALSE(store.owningFrameSet(0));
    CHECK_FALSE(store.find(5));
    CHECK(store.listIds() == std::vector<std::uint16_t>{file});
    CHECK(store.count() == 1);

    draft.frames.front().delay = 15;
    cache.editStaged([&](const Cache& stage) { FrameStore(stage).update(file, draft); }, [](const Cache&) {});
    store.refresh();
    CHECK(reference->frame().delay == 3);
    CHECK(store.findFrame(5)->frame().delay == 15);
    FrameStore cold(cache);
    CHECK(*cold.read(file) == draft);

    const auto saved = ArchiveReader{}.read(config, 5);
    CHECK(saved.get("midi_index").payload == unrelated);
    CHECK(ByteReader(saved.get("anim_version").payload).readU16() == 2);
    CHECK(ByteReader(std::span(saved.get("anim_index").payload).last(2)).readU16() == 1);
    const auto dat = temporary.bytes("main_file_cache.dat");
    const auto configIndex = temporary.bytes("main_file_cache.idx0");
    const auto frameIndex = temporary.bytes("main_file_cache.idx2");
    CHECK_THROWS_AS(cache.editStaged([&](const Cache& stage) {
        FrameStore(stage).create(draft);
    }, [](const Cache&) {}), std::invalid_argument);
    CHECK_THROWS_AS(cache.editStaged([&](const Cache& stage) {
        FrameStore(stage).update(file, setWith(6));
    }, [](const Cache&) {}), std::invalid_argument);
    CHECK(temporary.bytes("main_file_cache.dat") == dat);
    CHECK(temporary.bytes("main_file_cache.idx0") == configIndex);
    CHECK(temporary.bytes("main_file_cache.idx2") == frameIndex);

    draft.frames.front().delay = 20;
    cache.editStaged([&](const Cache& stage) { FrameStore(stage).update(file, draft); }, [](const Cache&) {});
    CHECK(cold.findFrame(5)->frame().delay == 15);
    FrameStore reader(cache);
    CHECK(reader.findFrame(5)->frame().delay == 20);
    store.refresh();
    CHECK(store.read(file) != first);
    CHECK(reference->frame().delay == 3);
    CHECK_THROWS_AS(cold.create(draft), std::logic_error);
}

TEST_CASE("Native fixture frame sets round trip and agree with the frame index", "[animation-store][animation-codec]") {
    const auto* fixture = std::getenv("ELDORIA_ASSET_TEST_CACHE");
    if (!fixture) {
        SKIP("Set ELDORIA_ASSET_TEST_CACHE to the native review cache");
    }
    const Cache cache(fixture);
    const FrameStore frames(cache);
    const auto archive = ArchiveReader{}.read(cache.open(IndexId::Config), 5);
    const auto& index = archive.get("anim_index").payload;
    std::size_t frameCount = 0;
    for (const auto id : frames.listIds()) {
        CAPTURE(id);
        const auto set = frames.read(id);
        checkRoundTrip(*set, FrameEncoder{}, FrameDecoder{});
        for (const auto& frame : set->frames) {
            const auto reference = frames.findFrame(frame.id);
            REQUIRE(reference);
            CHECK(&reference->frame() == &frame);
            const auto offset = std::size_t{frame.id} * 2;
            REQUIRE(offset + 2 <= index.size());
            CHECK(ByteReader(std::span(index).subspan(offset, 2)).readU16() == id + 1);
            ++frameCount;
        }
    }
    REQUIRE(frameCount > 0);
    std::cout << frames.count() << " frame sets / " << frameCount << " native frames verified\n";
}

TEST_CASE("FrameStore allocates global IDs in staging and leaves the source intact on failure", "[animation-store]") {
    const TemporaryCache files;
    const Cache cache(files.root);
    REQUIRE(std::ofstream(files.root / ".asset-pipeline-copy").is_open());
    cache.editStaged([](const Cache& stage) {
        FrameStore seed(stage);
        REQUIRE(seed.create(setWith(0)) == 0);
        REQUIRE(seed.create(setWith(2)) == 1);
    }, [](const Cache&) {});
    auto draft = setWith(0);
    draft.frames.push_back({1, 2, {{0, 10, 0, 0}}});
    const auto dat = files.bytes("main_file_cache.dat");
    const auto index = files.bytes("main_file_cache.idx2");
    const auto config = files.bytes("main_file_cache.idx0");

    CHECK_THROWS(cache.editStaged([&](const Cache& staged) {
        const auto result = FrameStore(staged).createAllocatingIds(draft);
        CHECK(result.frameIds == std::vector<std::uint16_t>{1, 3});
        throw std::runtime_error("Abort related staged work");
    }, [](const Cache&) {}));
    CHECK(files.bytes("main_file_cache.dat") == dat);
    CHECK(files.bytes("main_file_cache.idx2") == index);
    CHECK(files.bytes("main_file_cache.idx0") == config);

    CreatedFrameSet result;
    cache.editStaged([&](const Cache& staged) {
        result = FrameStore(staged).createAllocatingIds(draft);
    }, [&](const Cache& cold) {
        FrameStore frames(cold);
        const auto saved = frames.read(result.fileId);
        REQUIRE(saved->frames.size() == 2);
        CHECK(saved->frames[0].id == 1);
        CHECK(saved->frames[1].id == 3);
        CHECK(frames.findFrame(2)->frame().transforms[0].x == 5);
    });
    CHECK(result.fileId == 2);
    CHECK(result.frameIds == std::vector<std::uint16_t>{1, 3});
    CHECK(draft.frames[0].id == 0);
    CHECK(draft.frames[1].id == 1);
}

TEST_CASE("A staged native cache publishes frame edits without changing unrelated assets", "[animation-store]") {
    const auto* fixture = std::getenv("ELDORIA_ASSET_TEST_CACHE");
    if (!fixture) {
        SKIP("Set ELDORIA_ASSET_TEST_CACHE to the native review cache");
    }
    const TemporaryCache temporary;
    const auto copy = [&](std::string_view name) {
        std::filesystem::copy_file(std::filesystem::path(fixture) / name, temporary.root / name,
                                   std::filesystem::copy_options::overwrite_existing);
        std::filesystem::permissions(temporary.root / name, std::filesystem::perms::owner_write,
                                     std::filesystem::perm_options::add);
    };
    copy("main_file_cache.dat");
    for (int index = 0; index < 5; ++index) {
        copy("main_file_cache.idx" + std::to_string(index));
    }
    const Cache cache(temporary.root);
    const auto config = cache.open(IndexId::Config);
    const auto before = ArchiveReader{}.read(config, 5);
    const auto nextFrame = before.get("anim_index").payload.size() / 2;
    REQUIRE(nextFrame < 65536);
    const auto frameId = static_cast<std::uint16_t>(nextFrame);
    const auto untouchedFile = cache.open(IndexId::Animations).get(0).storedBytes();
    const auto modelIndex = temporary.bytes("main_file_cache.idx1");
    const auto midiIndex = temporary.bytes("main_file_cache.idx3");
    const auto mapIndex = temporary.bytes("main_file_cache.idx4");

    REQUIRE(std::ofstream(temporary.root / ".asset-pipeline-copy").is_open());
    auto draft = setWith(frameId);
    std::uint16_t id = 0;
    std::optional<FrameReference> old;
    cache.editStaged([&](const Cache& stage) {
        FrameStore writer(stage);
        id = writer.create(draft);
        old = writer.findFrame(frameId);
        REQUIRE(old);
        draft.frames.front().transforms.front().x = -20;
        writer.update(id, draft);
    }, [](const Cache&) {});
    const FrameStore cold(cache);
    CHECK(*cold.read(id) == draft);
    CHECK(old->frame().transforms.front().x == 5);
    CHECK(cache.open(IndexId::Animations).get(0).storedBytes() == untouchedFile);
    CHECK(temporary.bytes("main_file_cache.idx1") == modelIndex);
    CHECK(temporary.bytes("main_file_cache.idx3") == midiIndex);
    CHECK(temporary.bytes("main_file_cache.idx4") == mapIndex);

    const auto after = ArchiveReader{}.read(config, 5);
    for (const auto& entry : before.list()) {
        if (entry.nameHash != hashName("anim_index") && entry.nameHash != hashName("anim_version") &&
            entry.nameHash != hashName("anim_crc")) {
            CHECK(after.get(entry.id).payload == entry.payload);
        }
    }
}

TEST_CASE("Frame publication requires the active Storage candidate", "[integration][animation-store]") {
    const TemporaryCache target;
    const TemporaryCache unrelated;
    const Cache cache(target.root);
    const Cache other(unrelated.root);
    const auto draft = setWith(9);
    const auto original = target.bytes("main_file_cache.dat");
    const auto originalIndex = target.bytes("main_file_cache.idx2");
    CHECK_THROWS_AS(FrameStore(cache).create(draft), std::logic_error);
    CHECK_THROWS_AS(cache.editStaged([](const Cache&) { FAIL("Unexpected edit on an unmarked cache"); },
                                    [](const Cache&) {}), std::invalid_argument);
    REQUIRE(std::ofstream(target.root / ".asset-pipeline-copy").is_open());
    REQUIRE(std::ofstream(unrelated.root / ".asset-pipeline-copy").is_open());
    CHECK_THROWS_AS(FrameStore(cache).createAllocatingIds(draft), std::logic_error);

    std::unique_ptr<FrameStore> retained;
    std::optional<eld::cache::Store> retainedStore;
    cache.editStaged([&](const Cache& candidate) {
        CHECK_THROWS_AS(FrameStore(other).create(draft), std::logic_error);
        const Cache reopened(candidate.list().front().path.parent_path());
        CHECK_THROWS_AS(FrameStore(reopened).create(draft), std::logic_error);
        CHECK_THROWS_AS(candidate.editStaged([](const Cache&) {}, [](const Cache&) {}), std::logic_error);
        retained = std::make_unique<FrameStore>(candidate);
        retainedStore = candidate.open(eld::cache::IndexId::Midi);
        auto rawWrite = std::async(std::launch::async, [&] {
            return retainedStore->create({{1},eld::binary::CompressionType::None});
        });
        CHECK_THROWS_AS(rawWrite.get(), std::logic_error);
        auto otherThread = std::async(std::launch::async, [&] { return retained->create(draft); });
        CHECK_THROWS_AS(otherThread.get(), std::logic_error);
        CHECK(retained->create(draft) == 0);
        CHECK(target.bytes("main_file_cache.dat") == original);
        CHECK(target.bytes("main_file_cache.idx2") == originalIndex);
    }, [&](const Cache& cold) {
        CHECK_THROWS_AS(retained->update(0, draft), std::logic_error);
        CHECK_THROWS_AS(FrameStore(cold).update(0, draft), std::logic_error);
        auto coldStore = cold.open(eld::cache::IndexId::Midi);
        CHECK_THROWS_AS(coldStore.create({{1},eld::binary::CompressionType::None}), std::logic_error);
        CHECK_THROWS_AS(retainedStore->create({{1},eld::binary::CompressionType::None}), std::logic_error);
        CHECK(*FrameStore(cold).read(0) == draft);
    });

    REQUIRE(retained);
    REQUIRE(retainedStore);
    CHECK_THROWS_AS(retainedStore->create({{1},eld::binary::CompressionType::None}), std::logic_error);
    CHECK(cache.open(eld::cache::IndexId::Midi).count() == 0);
    CHECK_THROWS_AS(retained->create(draft), std::logic_error);
    CHECK(FrameStore(other).count() == 0);
    CHECK(*FrameStore(cache).read(0) == draft);
}
