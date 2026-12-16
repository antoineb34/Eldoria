#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "archive/ArchiveReader.h"
#include "cache/Cache.h"
#include "definition/DefinitionIndex.h"
#include "definition/sequence/SequenceDecoder.h"
#include "definition/sequence/SequenceEncoder.h"
#include "definition/sequence/SequenceStore.h"
#include "definition/spot_animation/SpotAnimationDecoder.h"
#include "definition/spot_animation/SpotAnimationEncoder.h"
#include "definition/spot_animation/SpotAnimationStore.h"

namespace {
using Bytes = std::vector<std::uint8_t>;
using eld::sequence::SequenceDecoder;
using eld::sequence::SequenceDefinition;
using eld::sequence::SequenceEncoder;
using eld::spot_animation::SpotAnimationDecoder;
using eld::spot_animation::SpotAnimationDefinition;
using eld::spot_animation::SpotAnimationEncoder;

template<class Definition, class Encoder, class Decoder>
Bytes checkRoundTrip(const Definition& definition, Encoder encoder, Decoder decoder) {
    const auto payload = encoder.encode(definition);
    REQUIRE(decoder.decode(payload) == definition);
    CHECK(encoder.encode(decoder.decode(payload)) == payload);
    return payload;
}

template<class Store, class Encoder, class Decoder>
std::size_t checkNativeTable(const eld::archive::Archive& archive, std::string_view dataName,
                             std::string_view indexName, const Store& store, Encoder encoder, Decoder decoder) {
    const auto& data = archive.get(dataName).payload;
    const eld::definition::DefinitionIndex index(data, archive.get(indexName).payload, dataName);
    const auto ids = store.listIds();
    REQUIRE(ids.size() == index.count());
    REQUIRE_FALSE(ids.empty());
    for (std::size_t i = 0; i < ids.size(); ++i) {
        CAPTURE(dataName, i);
        REQUIRE(ids[i] == i);
        const auto record = decoder.decode(index.record(ids[i], data));
        CHECK(record == *store.read(ids[i]));
        CHECK(store.read(ids[i]) == store.read(ids[i]));
        checkRoundTrip(record, encoder, decoder);
    }
    CHECK_FALSE(store.contains(static_cast<std::uint16_t>(ids.size())));
    return ids.size();
}
}

TEST_CASE("SequenceEncoder writes all opcodes in native order", "[animation-definition-codec]") {
    const SequenceDefinition source{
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
    CHECK(checkRoundTrip(SequenceDefinition{.frameStep = 0, .packedData = 0}, SequenceEncoder{}, SequenceDecoder{}) ==
          Bytes{2, 0, 0, 12, 0, 0, 0, 0, 0});
}

TEST_CASE("SequenceEncoder enforces list widths and optional ID sentinels", "[animation-definition-codec]") {
    SequenceDefinition source;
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

TEST_CASE("SpotAnimationEncoder preserves references, shading and sparse recolor fields", "[animation-definition-codec]") {
    SpotAnimationDefinition source{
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
    CHECK_THROWS_AS(SpotAnimationEncoder{}.encode(SpotAnimationDefinition{.modelId = 65535}), std::invalid_argument);
    CHECK_THROWS_AS(SpotAnimationEncoder{}.encode(SpotAnimationDefinition{.sequenceId = 65535}), std::invalid_argument);
}

TEST_CASE("Native animation definition decoders reject malformed records", "[animation-definition-codec]") {
    CHECK_THROWS(SequenceDecoder{}.decode(Bytes{1, 1, 0, 0, 255}));
    CHECK_THROWS(SequenceDecoder{}.decode(Bytes{13, 0}));
    CHECK_THROWS(SequenceDecoder{}.decode(Bytes{0, 0}));
    CHECK_THROWS(SpotAnimationDecoder{}.decode(Bytes{59, 1}));
    CHECK_THROWS(SpotAnimationDecoder{}.decode(Bytes{3, 0}));
    CHECK_THROWS(SpotAnimationDecoder{}.decode(Bytes{0, 0}));
}

TEST_CASE("Native Sequence and Spot Animation definitions round trip independently of frames",
          "[animation-definition-codec][cache-fixture]") {
    const auto* cachePath = std::getenv("ELDORIA_ASSET_TEST_CACHE");
    if (!cachePath || !*cachePath) {
        SKIP("Set ELDORIA_ASSET_TEST_CACHE to the native review cache");
    }
    const eld::cache::Cache cache(cachePath);
    const auto archive = eld::archive::ArchiveReader{}.read(cache.open(eld::cache::IndexId::Config), 2);
    const auto sequences = checkNativeTable(archive, "seq.dat", "seq.idx", eld::sequence::SequenceStore(cache),
                                            SequenceEncoder{}, SequenceDecoder{});
    const auto spots = checkNativeTable(archive, "spotanim.dat", "spotanim.idx",
                                        eld::spot_animation::SpotAnimationStore(cache),
                                        SpotAnimationEncoder{}, SpotAnimationDecoder{});
    std::cout << "Round-tripped " << sequences << " Sequence definitions and " << spots << " Spot Animation definitions\n";
}
