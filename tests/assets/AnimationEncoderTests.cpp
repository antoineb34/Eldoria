#include <algorithm>
#include <array>
#include <bitset>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <optional>
#include <span>
#include <stdexcept>
#include <string_view>
#include <tuple>
#include <vector>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include "animation/AnimationDecoder.h"
#include "animation/AnimationEncoder.h"
#include "archive/Archive.h"
#include "binary/ByteReader.h"
#include "cache/Cache.h"
#include "message_animation/MessageAnimationDecoder.h"
#include "message_animation/MessageAnimationEncoder.h"
#include "sequence/SequenceDecoder.h"
#include "sequence/SequenceEncoder.h"
#include "spot_animation/SpotAnimationDecoder.h"
#include "spot_animation/SpotAnimationEncoder.h"

namespace {

using Bytes = std::vector<std::uint8_t>;
using eld::animation::AnimationData;
using eld::animation::AnimationDecoder;
using eld::animation::AnimationEncoder;
using eld::animation::AnimationFrameData;
using eld::animation::FrameTransform;
using eld::animation::SkeletonSlot;
using eld::animation::TransformType;
using eld::binary::ByteReader;
using eld::message_animation::MessageAnimationDecoder;
using eld::message_animation::MessageAnimationEncoder;
using eld::sequence::SequenceData;
using eld::sequence::SequenceDecoder;
using eld::sequence::SequenceEncoder;
using eld::sequence::SequenceFrameData;
using eld::spot_animation::SpotAnimationData;
using eld::spot_animation::SpotAnimationDecoder;
using eld::spot_animation::SpotAnimationEncoder;

bool sameFields(const AnimationData& a, const AnimationData& b) {
    const auto sameSlot = [](const SkeletonSlot& left, const SkeletonSlot& right) {
        return left.type == right.type && left.groups == right.groups;
    };
    const auto components = [](const FrameTransform& transform) {
        return std::tie(transform.slot, transform.x, transform.y, transform.z);
    };
    const auto sameFrame = [=](const AnimationFrameData& left, const AnimationFrameData& right) {
        return left.id == right.id && left.delay == right.delay &&
            std::ranges::equal(left.transforms, right.transforms, {}, components, components);
    };
    return std::ranges::equal(a.skeleton, b.skeleton, sameSlot) &&
        std::ranges::equal(a.frames, b.frames, sameFrame);
}

bool sameFields(const SequenceData& a, const SequenceData& b) {
    const auto frame = [](const SequenceFrameData& data) {
        return std::tie(data.primaryFrameId, data.secondaryFrameId, data.duration);
    };
    const auto fields = [](const SequenceData& data) {
        return std::tie(data.frameStep, data.interleaveOrder, data.stretches, data.priority,
                        data.shieldItemId, data.weaponItemId, data.maximumLoops,
                        data.animatingPrecedence, data.walkingPrecedence, data.replayMode, data.packedData);
    };
    return std::ranges::equal(a.frames, b.frames, {}, frame, frame) && fields(a) == fields(b);
}

bool sameFields(const SpotAnimationData& a, const SpotAnimationData& b) {
    const auto fields = [](const SpotAnimationData& data) {
        return std::tie(data.modelId, data.sequenceId, data.scaleX, data.scaleY, data.rotation,
                        data.ambient, data.contrast, data.recolorSources, data.recolorDestinations);
    };
    return fields(a) == fields(b);
}

bool sameFields(const eld::message_animation::MessageAnimationData&,
                const eld::message_animation::MessageAnimationData&) {
    return true; // The record has no fields other than the terminator.
}

template<class Data, class Encoder, class Decoder>
Bytes checkRoundTrip(const Data& source, Encoder encoder, Decoder decoder) {
    const auto bytes = encoder.encode(source);
    const auto decoded = decoder.decode(bytes);
    CHECK(sameFields(source, decoded));
    CHECK(encoder.encode(source) == bytes);
    CHECK(encoder.encode(decoded) == bytes);
    return bytes;
}

struct RecordCounts {
    std::size_t records = 0;
    std::size_t identical = 0;
};

template<class Encoder, class Decoder, class CheckRecord>
RecordCounts checkDefinitions(const eld::archive::Archive& archive, std::string_view dataName,
                              std::string_view indexName, Encoder encoder, Decoder decoder,
                              CheckRecord checkRecord) {
    CAPTURE(dataName);
    ByteReader records(archive.get(dataName).payload);
    ByteReader index(archive.get(indexName).payload);
    RecordCounts counts;
    counts.records = records.readU16();
    REQUIRE(counts.records > 0);
    REQUIRE(index.readU16() == counts.records);
    for (std::size_t id = 0; id < counts.records; ++id) {
        CAPTURE(id);
        const auto input = records.readSpan(index.readU16());
        const auto source = decoder.decode(input);
        checkRecord(source);
        const auto output = checkRoundTrip(source, encoder, decoder);
        counts.identical += std::ranges::equal(input, output);
    }
    REQUIRE(records.atEnd());
    REQUIRE(index.atEnd());
    return counts;
}

}

TEST_CASE("AnimationEncoder preserves frame order, delays, skeleton and every transform type", "[animation-codec]") {
    const AnimationData source{
        .id = 26,
        .skeleton = {{TransformType::Pivot, {255, 0, 255}}, {TransformType::Translate, {}},
                     {TransformType::Rotate, {8}}, {TransformType::Scale, {9, 7}},
                     {TransformType::Unknown4, {}}, {TransformType::Alpha, {1}},
                     {TransformType::Pivot, {0}}},
        .frames = {
            {65535, 255, {{0, 0, 0, 0}, {1, -16384, 63, 0}, {2, 64, -64, -65},
                          {3, 128, 0, 16383}, {4, 0, 0, 255}, {5, -7, 0, 0}}},
            {12, 0, {{3, 128, 128, 128}, {6, 0, 5, 0}}},
            {0, 0, {}}
        }
    };
    const auto bytes = checkRoundTrip(source, AnimationEncoder{}, AnimationDecoder{});
    CHECK(AnimationDecoder{}.decode(bytes).id == 0);
    CHECK(checkRoundTrip(AnimationData{}, AnimationEncoder{}, AnimationDecoder{}) == Bytes(11, 0));
}

TEST_CASE("AnimationEncoder canonicalizes omitted slots and keeps explicit default transforms", "[animation-codec]") {
    const Bytes native{
        0, 1,                 // Frame count
        0x12, 0x34, 3,        // Frame ID and declared slot count
        7, 4, 0,              // Explicit pivot axes, scale Z, omitted alpha
        0xc0, 0, 64, 64, 0xc0, 0x80,
        255,                  // Delay
        3, 0, 3, 5, 1, 255, 0, 0,
        0, 3, 0, 3, 0, 6, 0, 1
    };
    const auto source = AnimationDecoder{}.decode(native);
    const Bytes canonical{
        0, 1, 0x12, 0x34, 2,
        1, 1, 64, 0xc0, 0x80,
        255, 3, 0, 3, 5, 1, 255, 0, 0,
        0, 3, 0, 2, 0, 3, 0, 1
    };
    CHECK(checkRoundTrip(source, AnimationEncoder{}, AnimationDecoder{}) == canonical);
}

TEST_CASE("AnimationEncoder enforces all native stream lengths", "[animation-codec]") {
    AnimationData source;
    const AnimationEncoder encoder;
    const AnimationDecoder decoder;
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
        source.skeleton.resize(255);
        source.skeleton.back().groups.resize(255, 255);
        for (std::uint16_t i = 0; i < 257; ++i) {
            source.frames.push_back({i, 0, {{254, 0, 0, 0}}});
        }
        const auto bytes = checkRoundTrip(source, encoder, decoder);
        ByteReader footer(std::span<const std::uint8_t>(bytes).last(6));
        CHECK(footer.readU16() == 65535);
        source.frames.push_back({257, 0, {{0, 0, 0, 0}}});
    }
    SECTION("value width") {
        source.skeleton.resize(1);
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

TEST_CASE("AnimationEncoder rejects unrepresentable frame and skeleton data", "[animation-codec]") {
    AnimationData source{.skeleton = {{TransformType::Pivot, {}}, {TransformType::Scale, {7}}},
                         .frames = {{13, 0, {{0, 0, 0, 0}, {1, 128, 128, 128}}}}};
    SECTION("too many skeleton slots") { source.skeleton.resize(256); }
    SECTION("too many groups in a slot") { source.skeleton[1].groups.resize(256); }
    SECTION("unknown transform type") { source.skeleton[1].type = static_cast<TransformType>(6); }
    SECTION("duplicate frame ID") { source.frames.push_back(source.frames.front()); }
    SECTION("missing skeleton slot") { source.frames[0].transforms[1].slot = 2; }
    SECTION("duplicate transform slot") { source.frames[0].transforms[1].slot = 0; }
    SECTION("reordered transform slots") { std::ranges::reverse(source.frames[0].transforms); }
    SECTION("negative signed-smart overflow") { source.frames[0].transforms[1].x = -16385; }
    SECTION("positive signed-smart overflow") { source.frames[0].transforms[1].z = 16384; }

    Bytes result{42};
    CHECK_THROWS_AS(result = AnimationEncoder{}.encode(source), std::invalid_argument);
    CHECK(result == Bytes{42});
}

TEST_CASE("SequenceEncoder writes all opcodes in native order", "[animation-codec]") {
    const SequenceData source{
        .frames = {{0, std::nullopt, 65535}, {65535, 65534, 0}},
        .frameStep = 65535,
        .interleaveOrder = {255, 0, 254},
        .stretches = true,
        .priority = 255,
        .shieldItemId = 0,
        .weaponItemId = 65534,
        .maximumLoops = 0,
        .animatingPrecedence = 0,
        .walkingPrecedence = 255,
        .replayMode = 255,
        .packedData = 0xffffffffu
    };
    const Bytes expected{1, 2, 0, 0, 255, 255, 255, 255, 255, 255, 255, 254, 0, 0,
                         2, 255, 255, 3, 3, 255, 0, 254, 4, 5, 255, 6, 0, 0, 7, 255, 254,
                         8, 0, 9, 0, 10, 255, 11, 255, 12, 255, 255, 255, 255, 0};
    CHECK(checkRoundTrip(source, SequenceEncoder{}, SequenceDecoder{}) == expected);
    const auto defaults = SequenceDecoder{}.decode(Bytes{8, 99, 5, 5, 11, 2, 1, 0, 3, 0, 6, 255, 255, 0});
    CHECK(checkRoundTrip(defaults, SequenceEncoder{}, SequenceDecoder{}) == Bytes{0});
    CHECK(checkRoundTrip(SequenceData{.frameStep = 0, .packedData = 0}, SequenceEncoder{}, SequenceDecoder{}) ==
          Bytes{2, 0, 0, 12, 0, 0, 0, 0, 0});
}

TEST_CASE("SequenceEncoder enforces list widths and optional ID sentinels", "[animation-codec]") {
    SequenceData source;
    source.frames.resize(255, {1, 0, 0});
    source.interleaveOrder.resize(255, 254);
    checkRoundTrip(source, SequenceEncoder{}, SequenceDecoder{});
    SECTION("frame count") { source.frames.resize(256); }
    SECTION("interleave count") { source.interleaveOrder.resize(256); }
    SECTION("secondary frame") { source.frames.back().secondaryFrameId = 65535; }
    SECTION("shield item") { source.shieldItemId = 65535; }
    SECTION("weapon item") { source.weaponItemId = 65535; }
    CHECK_THROWS_AS(SequenceEncoder{}.encode(source), std::invalid_argument);
}

TEST_CASE("SpotAnimationEncoder preserves references, shading and sparse recolor fields", "[animation-codec]") {
    SpotAnimationData source{
        .id = 123,
        .modelId = 0,
        .sequenceId = 65534,
        .scaleX = 0,
        .scaleY = 65535,
        .rotation = 65535,
        .ambient = 255,
        .contrast = 255
    };
    source.recolorSources[0] = 0;
    source.recolorSources[9] = 65535;
    source.recolorDestinations[0] = 65535;
    source.recolorDestinations[5] = 17;
    const Bytes expected{1, 0, 0, 2, 255, 254, 4, 0, 0, 5, 255, 255, 6, 255, 255,
                         7, 255, 8, 255, 40, 0, 0, 49, 255, 255, 50, 255, 255, 55, 0, 17, 0};
    CHECK(checkRoundTrip(source, SpotAnimationEncoder{}, SpotAnimationDecoder{}) == expected);
    const auto defaults = SpotAnimationDecoder{}.decode(Bytes{1, 255, 255, 2, 255, 255, 5, 0, 128, 0});
    CHECK(checkRoundTrip(defaults, SpotAnimationEncoder{}, SpotAnimationDecoder{}) == Bytes{0});
    CHECK_THROWS_AS(SpotAnimationEncoder{}.encode(SpotAnimationData{.modelId = 65535}), std::invalid_argument);
    CHECK_THROWS_AS(SpotAnimationEncoder{}.encode(SpotAnimationData{.sequenceId = 65535}), std::invalid_argument);
}

TEST_CASE("MessageAnimationEncoder writes the terminal-only native record", "[animation-codec]") {
    const eld::message_animation::MessageAnimationData source{.id = 65535};
    CHECK(checkRoundTrip(source, MessageAnimationEncoder{}, MessageAnimationDecoder{}) == Bytes{0});
}

TEST_CASE("Native animation readers reject truncated sections and invalid opcodes", "[animation-codec]") {
    auto bundle = AnimationEncoder{}.encode(AnimationData{.skeleton = {{TransformType::Pivot, {}}}});
    bundle[bundle.size() - 8] = 1; // Inconsistent frame header length.
    CHECK_THROWS(AnimationDecoder{}.decode(bundle));
    CHECK_THROWS(AnimationDecoder{}.decode(Bytes(10, 0)));
    CHECK_THROWS(SequenceDecoder{}.decode(Bytes{1, 1, 0, 0, 255}));
    CHECK_THROWS(SequenceDecoder{}.decode(Bytes{13, 0}));
    CHECK_THROWS(SpotAnimationDecoder{}.decode(Bytes{59, 1}));
    CHECK_THROWS(SpotAnimationDecoder{}.decode(Bytes{3, 0}));
    CHECK_THROWS(MessageAnimationDecoder{}.decode(Bytes{0, 0}));
    CHECK_THROWS(MessageAnimationDecoder{}.decode(Bytes{1}));
}

TEST_CASE("Native animation encoders round trip every frame bundle and definition in the cache",
          "[animation-codec][cache-fixture]") {
    const auto* path = std::getenv("ELDORIA_ASSET_TEST_CACHE");
    if (!path || !*path) {
        SKIP("Set ELDORIA_ASSET_TEST_CACHE to the native review cache");
    }
    INFO(path);
    const eld::cache::Cache cache(path);
    const auto animations = cache.open(eld::cache::IndexId::Animations);
    const auto entries = animations.list();
    REQUIRE_FALSE(entries.empty());
    std::bitset<65536> frameIds;
    std::size_t identicalBundles = 0;
    for (const auto& entry : entries) {
        CAPTURE(entry.fileId);
        const auto input = animations.get(entry.fileId).getBytes();
        const auto source = AnimationDecoder{}.decode(input);
        for (const auto& frame : source.frames) {
            REQUIRE_FALSE(frameIds.test(frame.id));
            frameIds.set(frame.id);
        }
        const auto output = checkRoundTrip(source, AnimationEncoder{}, AnimationDecoder{});
        identicalBundles += output == input;
    }

    const auto config = eld::archive::load(cache.open(eld::cache::IndexId::Config), 2);
    const auto sequences = checkDefinitions(config, "seq.dat", "seq.idx", SequenceEncoder{}, SequenceDecoder{},
        [&frameIds](const SequenceData& data) {
            CHECK(std::ranges::all_of(data.frames, [&](const SequenceFrameData& frame) {
                return frameIds.test(frame.primaryFrameId) &&
                    (!frame.secondaryFrameId || frameIds.test(*frame.secondaryFrameId));
            }));
        });
    const auto spots = checkDefinitions(config, "spotanim.dat", "spotanim.idx",
        SpotAnimationEncoder{}, SpotAnimationDecoder{}, [](const auto&) {});
    const auto messages = checkDefinitions(config, "mesanim.dat", "mesanim.idx",
        MessageAnimationEncoder{}, MessageAnimationDecoder{}, [](const auto&) {});

    std::cout << "Animation fixture " << path
              << " bundles=" << entries.size() << " identicalBundles=" << identicalBundles
              << " frames=" << frameIds.count() << " bases=" << entries.size()
              << " sequences=" << sequences.records << " identicalSequences=" << sequences.identical
              << " spots=" << spots.records << " identicalSpots=" << spots.identical
              << " messages=" << messages.records << " identicalMessages=" << messages.identical << '\n';
}
