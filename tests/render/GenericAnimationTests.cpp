#include <filesystem>
#include <fstream>
#include <limits>
#include <numbers>
#include <utility>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "animation/AnimationCompiler.h"
#include "animation/AnimationPlayer.h"
#include "animation/FrameDecoder.h"
#include "animation/FrameEncoder.h"
#include "animation/ModelAnimator.h"
#include "archive/ArchiveWriter.h"
#include "image/texture/TextureStore.h"
#include "model/ModelBuilder.h"
#include "render/model/Pose.h"
#include "texture/TextureLibrary.h"

namespace {

using namespace eld::graphics;
using namespace eld::graphics::model;
using eld::math::Mat4;

struct LocalCache {
    std::filesystem::path path;

    LocalCache() {
        auto pattern = (std::filesystem::temp_directory_path() / "eldoria-animation-rig-XXXXXX").string();
        REQUIRE(::mkdtemp(pattern.data()));
        path = pattern;
        REQUIRE(std::ofstream(path / "main_file_cache.dat").is_open());
        for (int index = 0; index < 5; ++index) {
            REQUIRE(std::ofstream(path / ("main_file_cache.idx" + std::to_string(index))).is_open());
        }
        auto config = eld::cache::Cache(path).open(eld::cache::IndexId::Config);
        for (std::uint16_t id = 0; id <= 6; ++id) {
            REQUIRE(config.create({eld::archive::ArchiveWriter{}.serialize(), eld::binary::CompressionType::None}) == id);
        }
    }

    ~LocalCache() {
        std::error_code ignored;
        std::filesystem::remove_all(path, ignored);
    }
};

ModelDocument rig(bool weighted) {
    ModelDocument document;
    Mesh mesh{.id = document.allocateId()};
    mesh.vertices = {{document.allocateId(), {0, 0, 2}}, {document.allocateId(), {2, 0, 2}}, {document.allocateId(), {0, 2, 2}}};
    mesh.faces.push_back({.id = document.allocateId()});
    for (const auto& vertex : mesh.vertices) {
        mesh.faces[0].corners.push_back({document.allocateId(), vertex.id});
    }
    connectFaces(document, mesh);
    const auto meshId = mesh.id;
    const auto root = document.allocateId();
    const auto child = document.allocateId();
    const auto first = document.allocateId();
    const auto second = document.allocateId();
    const auto skeletonId = document.allocateId();
    const auto skinId = document.allocateId();
    document.nodes = {{.id = root}, {.id = child, .parent = root},
                      {.id = document.allocateId(), .mesh = meshId, .skin = skinId}};
    document.skeletons.push_back({skeletonId, "Rig", {{first, root, "Root"}, {second, child, "Child"}}});
    document.skins.push_back({skinId, meshId, skeletonId, {}});
    for (const auto& vertex : mesh.vertices) {
        document.skins[0].weights.push_back({vertex.id, first, weighted ? 0.25 : 1});
        if (weighted) document.skins[0].weights.push_back({vertex.id, second, 0.75});
    }
    document.meshes.push_back(std::move(mesh));

    AnimationClip clip{.id = document.allocateId(), .name = "Move", .duration = 0.12};
    clip.tracks.push_back({root, TrackProperty::Translation, Interpolation::Step,
                           {{0, {0, 0, 0, 0}}, {0.04, {2, -1, 0, 0}}}});
    if (weighted) {
        clip.tracks.push_back({child, TrackProperty::Scale, Interpolation::Linear,
                               {{0, {1, 1, 1, 0}}, {0.08, {2, 2, 2, 0}}}});
        clip.tracks.push_back({child, TrackProperty::Rotation, Interpolation::Linear,
                               {{0, {0, 0, 0, 1}}, {0.08, {0, 0, 1, 0}}}});
    }
    document.animations.push_back(std::move(clip));
    return document;
}

}

TEST_CASE("Generic animation shares a rig across independent players and evaluates TRS", "[generic-animation]") {
    const LocalCache files;
    const eld::cache::Cache cache(files.path);
    const eld::assets::image::TextureStore textures(cache);
    TextureLibrary library(textures);
    auto document = rig(true);
    auto rigidNode = document.nodes.back();
    rigidNode.skin.reset();
    rigidNode.id = document.allocateId();
    rigidNode.transform.position = {5, 0, 0};
    document.nodes.push_back(rigidNode);
    const auto source = std::make_shared<const ModelDocument>(document);
    const auto clip = AnimationBuilder{}.build(source, document.animations.front().id);
    const ModelAnimator animator(source, ModelBuilder(library));

    AnimationPlayer a;
    AnimationPlayer b;
    a.setAnimation(clip);
    b.setAnimation(clip);
    CHECK(a.animation() == b.animation());
    CHECK(a.update(40));
    CHECK(a.sampleMilliseconds() == 40);
    CHECK(b.sampleMilliseconds() == 0);
    REQUIRE(animator.model()->meshes.size() == 2);
    const auto evaluated = animator.pose(*clip, a.sampleMilliseconds());
    const auto& skin = evaluated->meshes()[0];
    const auto jointPoint = skin.palette[1].transformPoint({2, 0, 2});
    CHECK(jointPoint.x == Catch::Approx(2).margin(0.00001));
    CHECK(jointPoint.y == Catch::Approx(2).margin(0.00001));
    CHECK(jointPoint.z == Catch::Approx(3));
    const auto bind = animator.pose(*clip, b.sampleMilliseconds());
    CHECK(bind->meshes()[0].palette[1].transformPoint({2, 0, 2}).x == 2);
    const auto skinned = eld::render::deformModel(animator.model(), *evaluated);
    CHECK(skinned->meshes[0].vertices[1].position.x == Catch::Approx(2.5f));
    CHECK(skinned->meshes[0].vertices[1].position.y == Catch::Approx(1.25f));
    CHECK(skinned->meshes[1].vertices[1].position.x == 7);
    CHECK(animator.model()->meshes[0].vertices[1].position.x == 2);

    CHECK(a.stepForward());
    CHECK(a.sampleMilliseconds() == 80);
    CHECK(a.stepForward());
    CHECK(a.sampleMilliseconds() == 120);
    CHECK(a.isLooping());
    CHECK(a.update(1));
    CHECK(a.sampleMilliseconds() == Catch::Approx(1));
    b.setLooping(false);
    CHECK(b.update(500));
    CHECK(b.sampleMilliseconds() == 120);
    CHECK(b.isComplete());
    CHECK_FALSE(b.isPlaying());
}

TEST_CASE("Generic cubic tracks use tangents and reject ambiguous or nonfinite inputs", "[generic-animation]") {
    const LocalCache files;
    const eld::cache::Cache cache(files.path);
    const eld::assets::image::TextureStore textures(cache);
    TextureLibrary library(textures);
    auto document = rig(false);
    auto& track = document.animations[0].tracks[0];
    track.interpolation = Interpolation::Cubic;
    track.keys = {{0, {0,0,0,0}, {}, {100,0,0,0}}, {0.08, {0,0,0,0}, {}, {}}};
    const auto source = std::make_shared<const ModelDocument>(document);
    const auto clip = AnimationBuilder{}.build(source, document.animations[0].id);
    const ModelAnimator animator(source, ModelBuilder(library));
    const auto evaluated = animator.pose(*clip, 40);
    CHECK(evaluated->meshes()[0].palette[0].m[3][0] == Catch::Approx(1.0f));
    CHECK_THROWS(animator.pose(*clip, std::numeric_limits<double>::quiet_NaN()));
    const auto other = AnimationBuilder{}.build(std::make_shared<const ModelDocument>(document), document.animations[0].id);
    CHECK_THROWS(animator.pose(*other, 40));
    document.animations[0].tracks.push_back(track);
    CHECK_THROWS(AnimationBuilder{}.build(std::make_shared<const ModelDocument>(document), document.animations[0].id));
}

TEST_CASE("Generic native compilation preserves the exact stepped translation and native cycle durations", "[generic-animation]") {
    const auto source = rig(false);
    auto geometry = source;
    geometry.animations.clear();
    const auto native = ModelCompiler{}.compile(geometry);
    const auto compile = [&](const ModelDocument& document) {
        return AnimationCompiler{}.compile(document, document.animations.front().id, native);
    };
    const auto compiled = compile(source);
    REQUIRE(compiled.frameSet.frames.size() == 2);
    CHECK(compiled.frameDurations == std::vector<std::uint16_t>{2, 4});
    CHECK(compiled.frameSet == compile(source).frameSet);
    const auto decoded = eld::assets::animation::FrameDecoder{}.decode(eld::assets::animation::FrameEncoder{}.encode(compiled.frameSet));
    CHECK(decoded == compiled.frameSet);
    const auto posed = ModelAnimator{}.apply(native, decoded.frames.at(1), decoded.skeleton.slots);
    CHECK(posed.mesh.vertices.at(0).x == 2);
    CHECK(posed.mesh.vertices.at(0).y == 1);

    SECTION("rejects blended binding") {
        CHECK_THROWS_AS(compile(rig(true)), AnimationCompileError);
    }
    SECTION("rejects fractional and overflowing translations") {
        auto invalid = source;
        invalid.animations[0].tracks[0].keys[1].value.x = 0.25f;
        CHECK_THROWS_AS(compile(invalid), AnimationCompileError);
        invalid.animations[0].tracks[0].keys[1].value.x = 16384;
        CHECK_THROWS_AS(compile(invalid), AnimationCompileError);
    }
    SECTION("rejects non-native timing and interpolation") {
        auto invalid = source;
        invalid.animations[0].tracks[0].keys[1].time = 0.03;
        CHECK_THROWS_AS(compile(invalid), AnimationCompileError);
        invalid = source;
        invalid.animations[0].duration.reset();
        CHECK_THROWS_AS(compile(invalid), AnimationCompileError);
        invalid = source;
        invalid.animations[0].tracks[0].interpolation = Interpolation::Linear;
        CHECK_THROWS_AS(compile(invalid), AnimationCompileError);
    }
    SECTION("rejects a timeline exceeding the sequence frame count") {
        auto invalid = source;
        invalid.animations[0].duration = 6;
        auto& keys = invalid.animations[0].tracks[0].keys;
        keys.clear();
        for (unsigned tick = 0; tick < 256; ++tick) {
            keys.push_back({tick * 0.02, {static_cast<float>(tick), 0, 0, 0}});
        }
        CHECK_THROWS_AS(compile(invalid), AnimationCompileError);
    }
}
