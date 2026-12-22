#include <catch2/catch_test_macros.hpp>

#include "animation/AnimationBuilder.h"
#include "animation/ModelCompatibility.h"
#include "explorer/NativePlayback.h"

namespace {

using namespace eld::assets::animation;
using eld::assets::model::Model;
using eld::elforge::DocumentPlayback;
using eld::elforge::restoreNativePlayback;
using eld::forge::animation::modelCompatibility;
using eld::graphics::AnimationBuilder;
using eld::graphics::AnimationPlayer;

TEST_CASE("Native model preview checks only the primary channels and distinguishes face skins",
          "[forge-animation][animation-tools]") {
    FrameSet frames;
    frames.skeleton.slots = {{TransformType::Pivot, {10}}, {TransformType::Rotate, {0, 3}},
                             {TransformType::Alpha, {3}}, {TransformType::Scale, {7}}};
    frames.frames = {{27, 2, {{1, 0, 16, 0}}}, {8, 1, {{2, 12}}}, {9, 5, {{3, 150, 128, 128}}}};
    const eld::sequence::SequenceDefinition sequence{
        .frames = {{27, 9, 1}, {8, {}, 1}, {27, {}, 2}}
    };
    const auto motion = AnimationBuilder{}.build(sequence, frames);
    Model mesh;
    mesh.vertices.push_back({0, 0, 0, 7});
    const auto rejected = modelCompatibility(mesh, *motion);
    CHECK_FALSE(rejected.compatible);
    CHECK(rejected.requestedGroups == 3);
    CHECK(rejected.matchedGroups == 0);

    mesh.vertices.push_back({1, 2, 3, 3});
    mesh.vertices.push_back({4, 5, 6, 3});
    const auto partial = modelCompatibility(mesh, *motion);
    CHECK(partial.compatible);
    CHECK(partial.matchedGroups == 1);
    CHECK(partial.message.find("Unmatched") != std::string::npos);

    mesh.vertices.front().skin = 0;
    mesh.faces.push_back({.a = 0, .b = 1, .c = 2, .skin = 3});
    const auto all = modelCompatibility(mesh, *motion);
    CHECK(all.compatible);
    CHECK(all.matchedGroups == all.requestedGroups);
    CHECK(all.matchedGroups == 3);
}

TEST_CASE("Native model preview distinguishes rest poses, unsupported channels and empty groups",
          "[forge-animation][animation-tools]") {
    FrameSet frames;
    frames.skeleton.slots = {{TransformType::Pivot, {}}, {TransformType::Unknown4, {1}}};
    frames.frames = {{27, 2, {{0, 0, 16, 0}}}};
    const auto preview = [&] { return modelCompatibility(Model{}, *AnimationBuilder{}.build(frames)); };
    CHECK(preview().compatible);
    frames.frames.front().transforms.push_back({1, 2});
    CHECK_FALSE(preview().compatible);
    frames.skeleton.slots.back() = {TransformType::Translate, {}};
    CHECK_FALSE(preview().compatible);
    CHECK(preview().message.find("Assign skin groups") != std::string::npos);
    eld::graphics::Animation clip;
    clip.clip.emplace();
    CHECK_FALSE(modelCompatibility(Model{}, clip).compatible);
    AnimationPlayer player;
    CHECK_THROWS_AS(restoreNativePlayback(player, std::make_shared<const eld::graphics::Animation>(clip), {}),
                    std::invalid_argument);
}

TEST_CASE("A native frame editor preserves frame identity after delays change without a model",
          "[forge-animation][animation-tools]") {
    FrameSet frames;
    frames.frames = {{81, 0, {}}, {17, 5, {}}};
    AnimationPlayer player;
    const auto motion = [&] { return AnimationBuilder{}.build(frames); };
    restoreNativePlayback(player, motion(), {});
    CHECK_FALSE(player.isPlaying());
    CHECK(player.frameIndex() == 0);
    CHECK(player.currentFrameDurationMilliseconds() == 20);
    player.seekMilliseconds(27);
    player.setLooping(false);
    player.setSpeed(.5f);
    const auto saved = DocumentPlayback::capture(player);
    restoreNativePlayback(player, motion(), saved, 17);
    CHECK(player.sampleMilliseconds() == 27);
    frames.frames.front().delay = 6;
    restoreNativePlayback(player, motion(), saved, 17);
    CHECK(player.currentFrame()->frame().id == 17);
    CHECK(player.sampleMilliseconds() == 120);
    CHECK_FALSE(player.isLooping());
    CHECK(player.speed() == .5f);
    frames.frames.pop_back();
    restoreNativePlayback(player, motion(), saved, 17);
    CHECK(player.currentFrame()->frame().id == 81);
    frames.frames.clear();
    restoreNativePlayback(player, motion(), saved);
    CHECK_FALSE(player.currentFrame());
    CHECK_FALSE(player.isPlaying());
}

TEST_CASE("Repeated sequence frames preserve time and playback options across model changes",
          "[forge-animation][animation-tools]") {
    FrameSet frames;
    frames.frames = {{1, 1, {}}, {12, 3, {}}};
    const eld::sequence::SequenceDefinition sequence{
        .frames = {{1, {}, 0}, {12, {}, 0}, {1, {}, 2}}, .frameStep = 2
    };
    const auto motion = AnimationBuilder{}.build(sequence, frames);
    AnimationPlayer player;
    restoreNativePlayback(player, motion, DocumentPlayback{85, .5f, true, true});
    CHECK(player.currentFrame()->frame().id == 1);
    CHECK(player.frameIndex() == 2);
    CHECK(player.isPlaying());
    CHECK(player.update(70));
    CHECK(player.frameIndex() == 1);
    CHECK(player.sampleMilliseconds() == 20);
}

} // namespace
