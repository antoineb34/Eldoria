#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <limits>

#include <catch2/catch_test_macros.hpp>

#include "Assets.h"
#include "animation/AnimationLibrary.h"
#include "animation/FrameEncoder.h"
#include "archive/ArchiveHashes.h"
#include "archive/ArchiveWriter.h"
#include "animation/AnimationPlayer.h"
#include "animation/ModelAnimator.h"

using namespace eld::graphics;

TEST_CASE("Native CPU deformation keeps implicit pivots, ordered transforms and per-face alpha", "[animation-playback]") {
    using namespace eld::assets::animation;
    const eld::assets::model::Model base{
        .vertices = {{0, 0, 0, 0}, {4, 0, 0, 0}, {0, 4, 0, 1}},
        .faces = {{.a = 0, .b = 1, .c = 2, .alpha = 250, .skin = 0},
                  {.a = 0, .b = 2, .c = 1, .alpha = 10, .skin = 0}}
    };
    const Skeleton skeleton{{{TransformType::Pivot, {0}}, {TransformType::Scale, {0}},
                             {TransformType::Rotate, {0}}, {TransformType::Translate, {0}},
                             {TransformType::Alpha, {0}}, {TransformType::Unknown4, {0}},
                             {TransformType::Alpha, {0}}}};
    const Frame frame{9, 1, {{1, 256, 128, 128}, {2, 0, 0, 64}, {3, 3, -2, 1},
                             {4, 1, 0, 0}, {5, 80, 80, 80}, {6, -1, 0, 0}}};
    const auto changed = ModelAnimator{}.apply(base, frame, skeleton.slots);
    CHECK(changed.stats.implicitPivots == 1);
    CHECK(changed.stats.ignoredUnknownType4 == 1);
    CHECK(changed.stats.alphaFaces == 4);
    CHECK(changed.mesh.vertices[0].x == 5);
    CHECK(changed.mesh.vertices[0].y == 2);
    CHECK(changed.mesh.vertices[0].z == 1);
    CHECK(changed.mesh.vertices[1].x == 5);
    CHECK(changed.mesh.vertices[1].y == -6);
    CHECK(changed.mesh.vertices[2].y == 4);
    CHECK(changed.mesh.faces[0].alpha == 247);
    CHECK(changed.mesh.faces[1].alpha == 10);
    CHECK(base.faces[0].alpha == 250);
    CHECK(base.vertices[0].x == 0);
}

TEST_CASE("Native animations resolve frame timing and share independent playback cursors", "[animation-playback]") {
    const auto* path = std::getenv("ELDORIA_ASSET_TEST_CACHE");
    if (!path) {
        SKIP("Set ELDORIA_ASSET_TEST_CACHE to the native review cache");
    }
    eld::asset::Assets assets(path);
    const auto walk = assets.sequences.read(819);
    REQUIRE_FALSE(walk->frames.empty());
    const auto primaryId = walk->frames.front().primaryFrameId;
    const auto reference = assets.frames.findFrame(primaryId);
    REQUIRE(reference);

    eld::sequence::SequenceDefinition definition{
        .frames = {{primaryId, primaryId, 2}, {primaryId, std::nullopt, 0}, {primaryId, std::nullopt, 3}},
        .frameStep = 2
    };
    const AnimationBuilder builder;
    const auto clip = builder.build(definition, assets.frames, 819);
    REQUIRE(clip->frames.size() == 3);
    CHECK(clip->frames[0].endMilliseconds == 40);
    const auto rawDuration = reference->frame().delay ? reference->frame().delay : 1u;
    CHECK(clip->frames[1].endMilliseconds == 40 + rawDuration * 20);
    CHECK(clip->duration() == 100 + rawDuration * 20);
    REQUIRE(clip->frames[0].secondary);
    CHECK(&clip->frames[0].secondary->frame() == &reference->frame());
    CHECK(AnimationPlayer::sample(*clip, 39, true).index == 0);
    CHECK(AnimationPlayer::sample(*clip, 40, true).index == 1);
    CHECK(AnimationPlayer::sample(*clip, clip->duration(), true).index == 1);
    CHECK(AnimationPlayer::sample(*clip, clip->duration(), false).completed);

    AnimationPlayer a;
    AnimationPlayer b;
    a.setAnimation(clip);
    b.setAnimation(clip);
    a.setSpeed(2);
    CHECK(a.update(20));
    CHECK(a.frameIndex() == 1);
    CHECK(b.frameIndex() == 0);
    a.pause();
    CHECK_FALSE(a.update(1000));
    CHECK(a.stepForward());
    CHECK(a.frameIndex() == 2);
    CHECK(a.stepForward());
    CHECK(a.frameIndex() == 1);
    CHECK(a.stepBackward());
    CHECK(a.frameIndex() == 0);
    a.seek(100);
    CHECK(a.frameIndex() == 2);
    a.setLooping(false);
    a.play();
    CHECK_FALSE(a.update(61));
    CHECK(a.isComplete());
    CHECK_FALSE(a.isPlaying());
    a.restart();
    CHECK(a.frameIndex() == 0);
    CHECK_FALSE(a.isComplete());
    CHECK_THROWS_AS(a.setSpeed(std::numeric_limits<float>::infinity()), std::invalid_argument);

    definition.frames[0].primaryFrameId = 65535;
    CHECK_THROWS_AS(builder.build(definition, assets.frames), std::runtime_error);
    definition.frames[0].primaryFrameId = primaryId;
    definition.frames[0].secondaryFrameId = 65535;
    CHECK_THROWS_AS(builder.build(definition, assets.frames), std::runtime_error);
}

TEST_CASE("AnimationLibrary rebuilds after FrameStore refresh and keeps old animations valid", "[animation-playback]") {
    const auto* path = std::getenv("ELDORIA_ASSET_TEST_CACHE");
    if (!path) {
        SKIP("Set ELDORIA_ASSET_TEST_CACHE to the native review cache");
    }
    eld::asset::Assets assets(path);
    AnimationLibrary library(assets.sequences, assets.frames);
    const auto old = library.get(819);
    REQUIRE_FALSE(old->frames.empty());
    CHECK(library.get(819) == old);
    assets.frames.refresh();
    const auto refreshed = library.get(819);
    REQUIRE(refreshed != old);
    CHECK(&refreshed->frames.front().primary.frame() != &old->frames.front().primary.frame());
    CHECK(refreshed->frames.front().primary.frame() == old->frames.front().primary.frame());
    CHECK(refreshed->duration() == old->duration());
    library.invalidate();
    CHECK(library.get(819) != refreshed);
}

TEST_CASE("AnimationLibrary refresh tracks changed sequence definitions without altering owned clips",
          "[animation-playback]") {
    using namespace eld;
    using namespace eld::assets::animation;
    struct Fixture {
        std::filesystem::path root;
        Fixture() {
            auto pattern = (std::filesystem::temp_directory_path() / "eldoria-animation-definition-XXXXXX").string();
            const auto* path = ::mkdtemp(pattern.data());
            REQUIRE(path);
            root = path;
            REQUIRE(std::ofstream(root / "main_file_cache.dat"));
            for (int index = 0; index < 5; ++index) {
                REQUIRE(std::ofstream(root / ("main_file_cache.idx" + std::to_string(index))));
            }
        }
        ~Fixture() { std::filesystem::remove_all(root); }
    };
    const Fixture fixture;
    const cache::Cache cache(fixture.root);
    constexpr auto Raw = binary::CompressionType::None;
    auto configuration = cache.open(cache::IndexId::Config);
    REQUIRE(configuration.create({{0}, Raw}) == 0);
    REQUIRE(configuration.create({{0}, Raw}) == 1);
    archive::ArchiveWriter archive;
    archive.add({archive::hashName("seq.dat"), {0, 0}});
    archive.add({archive::hashName("seq.idx"), {0, 0}});
    REQUIRE(configuration.create({archive.serialize(), Raw}) == 2);
    FrameSet frameSet;
    frameSet.frames = {{7, 3, {}}};
    REQUIRE(cache.open(cache::IndexId::Animations).create({FrameEncoder{}.encode(frameSet), Raw}) == 0);

    sequence::SequenceStore author(cache);
    const sequence::SequenceDefinition before{.frames = {{7, {}, 0}}};
    REQUIRE(author.create(before) == 0);
    const FrameStore frames(cache);
    const sequence::SequenceStore sequences(cache);
    AnimationLibrary library(sequences, frames);
    const auto original = library.get(0);
    REQUIRE(original->duration() == 60);
    sequences.refresh();
    CHECK(library.get(0) == original);

    auto updated = before;
    updated.frames[0].duration = 9;
    author.update(0, updated, &before);
    sequences.refresh();
    const auto rebuilt = library.get(0);
    CHECK(rebuilt != original);
    CHECK(rebuilt->duration() == 180);
    CHECK(original->duration() == 60);
    CHECK(&rebuilt->frames.front().primary.frame() == &original->frames.front().primary.frame());
}
