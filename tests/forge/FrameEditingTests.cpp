#include <array>
#include <cstdlib>
#include <filesystem>
#include <fstream>

#include <catch2/catch_test_macros.hpp>

#include "archive/ArchiveWriter.h"
#include "animation/AnimationBuilder.h"
#include "animation/AnimationPlayer.h"
#include "animation/FrameStore.h"
#include "animation/ModelAnimator.h"
#include "forge/animation/FrameEditing.h"
#include "forge/animation/FrameSession.h"
#include "model/ModelLibrary.h"
#include "render/backend/software/SoftwareRenderer.h"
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
    FrameStore frames(cache, FrameStore::Access::IsolatedStaging);
    FrameSet draft;
    insertSlot(draft, 0, {TransformType::Translate, {0}});
    createFrame(draft, 517, 2);
    setTransform(draft, 517, {0, 0, 0, 0});
    duplicateFrame(draft, 517, 518);
    setTransform(draft, 518, {0, 10, 0, 0});
    const eld::sequence::SequenceData sequence{.frames = {{517, {}, 0}, {518, {}, 0}}};
    eld::graphics::AnimationPlayer player;
    player.setAnimation(eld::graphics::AnimationBuilder{}.build(sequence, draft));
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
    const auto file = frames.create(draft);
    CHECK(*FrameStore(cache).read(file) == draft);
    setTransform(draft, 518, {0, 0, 0, 0});
    CHECK(draw(original->frames[1].primary) == 0);
    frames.update(file, draft);
    player.setAnimation(eld::graphics::AnimationBuilder{}.build(sequence, frames));
    player.seek(1);
    CHECK(draw(*player.currentFrame()) == 255);
}

TEST_CASE("Forge frame sessions undo, redo and reject a stale publication target", "[forge-animation]") {
    const TemporaryCache temporary;
    const Cache cache(temporary.root);
    FrameStore staging(cache, FrameStore::Access::IsolatedStaging);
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
    const auto file = created.publish(staging);
    CHECK_FALSE(created.undo());

    FrameSession first(staging, file);
    FrameSession second(staging, file);
    setDelay(draft, 58, 15);
    first.edit(draft);
    CHECK(first.publish(staging) == file);
    setDelay(draft, 58, 30);
    second.edit(draft);
    CHECK_THROWS_AS(second.publish(staging), std::runtime_error);
    CHECK(FrameStore(cache).read(file)->frames.front().delay == 15);
}
