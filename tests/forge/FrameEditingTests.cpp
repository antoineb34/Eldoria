#include <array>
#include <cstdlib>
#include <filesystem>
#include <fstream>

#include <catch2/catch_test_macros.hpp>

#include "archive/ArchiveHashes.h"
#include "archive/ArchiveReader.h"
#include "archive/ArchiveWriter.h"
#include "animation/AnimationBuilder.h"
#include "animation/AnimationPlayer.h"
#include "animation/FrameStore.h"
#include "animation/ModelAnimator.h"
#include "command/CommandExecutor.h"
#include "command/CommandReader.h"
#include "command/CommandWriter.h"
#include "forge/animation/FrameEditing.h"
#include "forge/animation/FrameSession.h"
#include "model/ModelLibrary.h"
#include "render/backend/software/SoftwareRenderer.h"
#include "session/Validation.h"
#include "image/texture/TextureStore.h"

namespace {

using namespace eld::assets::animation;
using namespace eld::forge::animation;
using eld::binary::CompressionType;
using eld::cache::Cache;
using eld::cache::IndexId;

class TemporaryCache {
public:
    TemporaryCache() {
        auto pattern = (std::filesystem::temp_directory_path() / "eldoria-frame-edit-XXXXXX").string();
        const auto* directory = ::mkdtemp(pattern.data());
        REQUIRE(directory);
        root = directory;
        REQUIRE(std::ofstream(root / "main_file_cache.dat").is_open());
        for (int index = 0; index < 5; ++index) {
            REQUIRE(std::ofstream(root / ("main_file_cache.idx" + std::to_string(index))).is_open());
        }
    }

    ~TemporaryCache() {
        std::error_code error;
        std::filesystem::remove_all(root, error);
    }

    std::filesystem::path root;
};

}

TEST_CASE("Forge native frame edits preserve slot references and reject invalid candidates", "[forge-animation]") {
    FrameSet draft;
    insertSlot(draft, 0, {TransformType::Pivot, {0}});
    insertSlot(draft, 1, {TransformType::Rotate, {0}});
    CHECK(createFrame(draft, 123, 12) == 123);
    setTransform(draft, 123, {1, 0, 16, 0});
    setTransform(draft, 123, {0, 0, 0, 0});
    CHECK(duplicateFrame(draft, 123, 124) == 124);
    insertSlot(draft, 1, {TransformType::Translate, {}});
    assignGroups(draft, 1, std::array<std::uint8_t, 2>{3, 7});
    CHECK(draft.frames.at(0).transforms.at(1).slot == 2);
    setTransform(draft, 124, {1, 5, 0, 0});
    setDelay(draft, 124, 23);
    setTransformType(draft, 2, TransformType::Unknown4);
    copyTransforms(draft, 124, 123);
    CHECK(draft.frames.at(0).transforms == draft.frames.at(1).transforms);
    CHECK(draft.frames.at(1).delay == 23);

    const auto before = draft;
    CHECK_THROWS_AS(duplicateFrame(draft, 123, 124), std::invalid_argument);
    CHECK_THROWS_AS(setTransform(draft, 124, {1, 16384, 0, 0}), std::invalid_argument);
    CHECK_THROWS_AS(removeSlot(draft, 3), std::out_of_range);
    CHECK(draft == before);

    removeSlot(draft, 1);
    CHECK(draft.frames.at(0).transforms.at(1).slot == 1);
    CHECK(draft.frames.at(1).transforms.size() == 2);
    removeTransform(draft, 123, 0);
    deleteFrame(draft, 124);
    CHECK(draft.frames.size() == 1);
    CHECK(draft.frames.front().transforms.size() == 1);
}

TEST_CASE("Forge previews and publishes a native frame set using ordinary animation and model builders", "[forge-animation]") {
    const TemporaryCache temporary;
    const Cache cache(temporary.root);
    auto config = cache.open(IndexId::Config);
    for (std::uint16_t id = 0; id <= 6; ++id) {
        REQUIRE(config.create({eld::archive::ArchiveWriter{}.serialize(), CompressionType::None}) == id);
    }
    const eld::assets::image::TextureStore textures(cache);
    eld::graphics::TextureLibrary textureLibrary(textures);
    const eld::assets::model::ModelStore assets(cache);
    eld::graphics::ModelLibrary models(assets, textureLibrary);
    FrameStore frames(cache);
    FrameSet draft;
    insertSlot(draft, 0, {TransformType::Translate, {0}});
    createFrame(draft, 517, 2);
    setTransform(draft, 517, {0, 0, 0, 0});
    duplicateFrame(draft, 517, 518);
    setTransform(draft, 518, {0, 10, 0, 0});
    const eld::sequence::SequenceDefinition sequence{.frames = {{517, {}, 0}, {518, {}, 0}}};
    eld::graphics::AnimationPlayer player;
    player.setAnimation(eld::graphics::AnimationBuilder{}.build(draft));
    REQUIRE(frames.count() == 0);

    const eld::assets::model::Model mesh{
        .vertices = {{-1, 1, 3, 0}, {1, 1, 3, 0}, {0, -1, 3, 0}},
        .faces = {{.a = 0, .b = 1, .c = 2, .color = 80}}
    };
    const eld::graphics::ModelAnimator animator;
    const auto draw = [&](const FrameReference& frame) {
        const auto deformed = animator.apply(mesh, frame.frame(), frame.skeleton().slots);
        eld::render::RenderScene scene;
        scene.camera.viewportWidth = 32;
        scene.camera.viewportHeight = 32;
        scene.objects.push_back({models.create(deformed.mesh)});
        const auto framebuffer = eld::render::SoftwareRenderer{}.render(scene, {0, 0, 0, 0});
        return static_cast<unsigned>(framebuffer.color().at(16, 16).alpha);
    };
    REQUIRE(player.currentFrame());
    CHECK(draw(*player.currentFrame()) == 255);
    REQUIRE(player.update(40));
    CHECK(draw(*player.currentFrame()) == 0);
    CHECK(mesh.vertices[0].x == -1);

    const auto original = player.animation();
    REQUIRE(std::ofstream(temporary.root / ".asset-pipeline-copy").is_open());
    std::uint16_t file = 0;
    cache.editStaged([&](const Cache& stage) { file = FrameStore(stage).create(draft); }, [](const Cache&) {});
    CHECK(*FrameStore(cache).read(file) == draft);
    setTransform(draft, 518, {0, 0, 0, 0});
    CHECK(draw(original->frames[1].primary) == 0);
    cache.editStaged([&](const Cache& stage) { FrameStore(stage).update(file, draft); }, [](const Cache&) {});
    frames.refresh();
    player.setAnimation(eld::graphics::AnimationBuilder{}.build(sequence, frames));
    player.seek(1);
    CHECK(draw(*player.currentFrame()) == 255);
}

TEST_CASE("Forge frame sessions undo, redo and reject a stale publication target", "[forge-animation]") {
    const TemporaryCache temporary;
    const Cache cache(temporary.root);
    REQUIRE(std::ofstream(temporary.root / ".asset-pipeline-copy").is_open());
    FrameStore staging(cache);
    FrameSession created;
    auto draft = created.draft();
    insertSlot(draft, 0, {TransformType::Alpha, {7}});
    createFrame(draft, 58, 12);
    setTransform(draft, 58, {0, 0, 0, 0});
    created.edit(draft);
    CHECK(created.undo());
    CHECK(created.draft().frames.empty());
    CHECK(created.redo());
    CHECK(created.draft() == draft);
    CHECK(staging.count() == 0);
    const auto file = created.commit(cache);
    CHECK_FALSE(created.undo());

    FrameSession first(staging, FrameTarget{file});
    FrameSession second(staging, FrameTarget{file});
    setDelay(draft, 58, 15);
    first.edit(draft);
    CHECK(first.commit(cache) == file);
    setDelay(draft, 58, 30);
    second.edit(draft);
    CHECK_THROWS_AS(second.commit(cache), std::runtime_error);
    CHECK(FrameStore(cache).read(file)->frames.front().delay == 15);
}

TEST_CASE("Forge frame recipes replay deterministically and publish through Storage staging", "[forge-animation]") {
    using eld::forge::CommandExecutor;
    using eld::forge::CommandReader;
    using eld::forge::CommandWriter;
    using eld::forge::ForgeError;

    const TemporaryCache temporary;
    const Cache cache(temporary.root);
    const FrameStore original(cache);
    auto config = cache.open(IndexId::Config);
    for (std::uint16_t id = 0; id < 5; ++id) {
        REQUIRE(config.create({eld::archive::ArchiveWriter{}.serialize(), CompressionType::None}) == id);
    }
    using eld::archive::hashName;
    const eld::archive::ArchiveWriter metadata(std::vector<eld::archive::ArchiveMember>{
        {hashName("anim_index"), {}}, {hashName("anim_crc"), {}},
        {hashName("anim_version"), {}}, {hashName("midi_index"), {1, 2, 3}}});
    REQUIRE(config.create({metadata.serialize(), CompressionType::None}) == 5);

    const auto recipe = CommandReader{}.read(R"({"format":"eldoria.forge","version":1,
      "target":{"type":"frame_set"},"commands":[
        {"type":"insert_slot","slot":0,"transform_type":0,"groups":[0]},
        {"type":"insert_slot","slot":1,"transform_type":3,"groups":[0]},
        {"type":"assign_groups","slot":0,"groups":[4,5]},
        {"type":"create_frame","id":8,"delay":1},
        {"type":"set_transform","id":8,"slot":0,"components":[0,0,0]},
        {"type":"duplicate_frame","source":8,"id":9},
        {"type":"set_delay","id":9,"delay":10},
        {"type":"set_transform_type","slot":1,"transform_type":1},
        {"type":"set_transform","id":9,"slot":1,"components":[3,-6,60]},
        {"type":"copy_transforms","source":9,"target":8},
        {"type":"remove_transform","id":8,"slot":0},
        {"type":"delete_frame","id":9},
        {"type":"remove_slot","slot":0}
      ]})");
    const auto canonical = CommandWriter{}.write(recipe);
    const auto replay = CommandReader{}.read(canonical);
    CHECK(CommandWriter{}.write(replay) == canonical);
    FrameSession authored(original, FrameTarget{});
    FrameSession repeated;
    CommandExecutor{}.execute(authored, recipe);
    CommandExecutor{}.execute(repeated, replay);
    const FrameSet expected{{{{TransformType::Translate, {0}}}}, {{8, 1, {{0, 3, -6, 60}}}}};
    CHECK(authored.draft() == expected);
    CHECK(repeated.draft() == expected);
    REQUIRE(authored.undo());
    CHECK(authored.draft().frames.empty());
    REQUIRE(authored.redo());
    CHECK(original.count() == 0);
    CHECK_THROWS_AS(authored.commit(cache), ForgeError);
    CHECK(original.count() == 0);

    REQUIRE(std::ofstream(temporary.root / ".asset-pipeline-copy").is_open());
    const auto id = authored.commit(cache);
    REQUIRE(id == 0);
    CHECK(*FrameStore(cache).read(id) == expected);
    CHECK(eld::archive::ArchiveReader{}.read(config, 5).get("midi_index").payload ==
          std::vector<std::uint8_t>{1, 2, 3});
    CHECK_FALSE(authored.undo());

    const auto rejected = CommandReader{}.read(R"({"format":"eldoria.forge","version":1,
      "target":{"type":"frame_set","id":0},"commands":[
        {"type":"set_delay","id":8,"delay":7},{"type":"delete_frame","id":9}
      ]})");
    CHECK_THROWS_AS(CommandExecutor{}.execute(authored, rejected), ForgeError);
    CHECK(authored.draft() == expected);
    CHECK(*FrameStore(cache).read(id) == expected);
    const auto update = CommandReader{}.read(R"({"format":"eldoria.forge","version":1,
      "target":{"type":"frame_set","id":0},"commands":[{"type":"set_delay","id":8,"delay":7}]})");
    const auto held = FrameStore(cache).findFrame(8);
    REQUIRE(held);
    CommandExecutor{}.execute(authored, update);
    CHECK(authored.commit(cache) == id);
    CHECK(held->frame().delay == 1);
    CHECK(FrameStore(cache).read(id)->frames.front().delay == 7);
}
