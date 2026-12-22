#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <fstream>
#include <memory>

#include "../support/CacheFixture.h"
#include "archive/ArchiveHashes.h"
#include "archive/ArchiveWriter.h"
#include "graphics/appearance/NpcAppearanceBuilder.h"
#include "graphics/model/ModelBuilder.h"
#include "render/backend/software/SoftwareRenderer.h"
#include "render/picking/ScenePicker.h"
#include "render/scene/Pose.h"

namespace {
using namespace eld;
using graphics::npcSurface;
using render::PickingProjection;
using render::ScenePicker;

assets::model::Model triangle(std::uint16_t color, float depth) {
    assets::model::Model result;
    result.vertices = {{-2,2,depth}, {2,2,depth}, {0,-2,depth}};
    result.faces = {{.a=0,.b=1,.c=2,.color=color}};
    return result;
}

struct NpcFixture {
    test::CacheFixture source;
    const cache::Cache cache = source.cache();

    NpcFixture() {
        using archive::hashName;
        REQUIRE(std::ofstream(source.root() / ".asset-pipeline-copy"));
        auto configs = cache.open(cache::IndexId::Config);
        constexpr auto raw = binary::CompressionType::None;
        for (int i=0; i<5; ++i) REQUIRE(configs.create({{0},raw}) == i);
        const archive::ArchiveWriter metadata{{{hashName("model_version"), {}}, {hashName("model_crc"), {}},
                                               {hashName("model_index"), {}}}};
        REQUIRE(configs.create({metadata.serialize(),raw}) == 5);
        REQUIRE(configs.create({archive::ArchiveWriter{}.serialize(),raw}) == 6);
        REQUIRE(assets::model::ModelStore(cache).create(triangle(410,8)) == 0);
    }
};

TEST_CASE("NPC assembly preserves repeated model occurrences, missing slots and dialogue heads",
          "[npc-components][graphics]") {
    const NpcFixture fixture;
    const assets::model::ModelStore models(fixture.cache);
    const graphics::NpcAppearanceBuilder builder;
    npc::NpcDefinition npc;
    npc.modelIds = {0,100,0};
    npc.headModelIds = {0};
    npc.scaleX = 192;
    npc.scaleY = 64;
    npc.recolors = {{410,756},{919,222}};
    const auto body = builder.build(npc,models);
    REQUIRE(body);
    REQUIRE(body->faces.size() == 2);
    const auto first = npcSurface(*body,0);
    const auto second = npcSurface(*body,1);
    REQUIRE(first);
    REQUIRE(second);
    CHECK(first->slot == 0);
    CHECK(second->slot == 2);
    CHECK(first->modelId == second->modelId);
    CHECK(second->modelId == 0);
    CHECK(second->faceIndex == 0);
    CHECK(second->combinedFace == 1);
    CHECK(second->originalColor == 410);
    CHECK(second->color == 756);
    CHECK_FALSE(second->dialogueHead);
    CHECK_FALSE(npcSurface(*body,2));
    CHECK(body->vertices.front().x == -3);
    CHECK(body->vertices.front().y == 1);

    const auto replacement = std::make_shared<const assets::model::Model>(triangle(919,5));
    const graphics::NpcModelOverrides overrides{{{false,2},{"temporary",replacement}}};
    const auto changed = builder.build(npc,models,false,overrides);
    REQUIRE(changed);
    REQUIRE(npcSurface(*changed,0));
    REQUIRE(npcSurface(*changed,1));
    CHECK(npcSurface(*changed,0)->color == 756);
    CHECK(npcSurface(*changed,1)->originalColor == 919);
    CHECK(npcSurface(*changed,1)->color == 222);
    CHECK(npcSurface(*changed,1)->modelId == 0);
    CHECK(npcSurface(*changed,1)->slot == 2);
    CHECK_FALSE(replacement->faces.front().provenance);

    const auto head = builder.build(npc,models,true,overrides);
    REQUIRE(head);
    REQUIRE(head->faces.size() == 1);
    const auto speaking = npcSurface(*head,0);
    REQUIRE(speaking);
    CHECK(speaking->dialogueHead);
    CHECK(speaking->slot == 0);
    CHECK(speaking->originalColor == 410);
    CHECK_FALSE(npcSurface(*models.read(0),0));
    CHECK(models.read(0)->faces[0].color == 410);
}

TEST_CASE("NPC picking resolves the visible native face of the submitted pose", "[npc-components][pose]") {
    const NpcFixture fixture;
    const assets::model::ModelStore models(fixture.cache);
    const assets::image::TextureStore images(fixture.cache);
    graphics::TextureLibrary textures(images);
    npc::NpcDefinition npc;
    npc.modelIds = {0,0};
    auto front = triangle(919,5);
    front.faces[0].alpha = 64;
    front.faces.insert(front.faces.begin(), {.a=0,.b=2,.c=1,.color=1024});
    const graphics::NpcModelOverrides overrides{{{false,1},{"local",std::make_shared<const assets::model::Model>(front)}}};
    const auto body = graphics::NpcAppearanceBuilder{}.build(npc,models,false,overrides);
    REQUIRE(body);

    render::RenderScene scene;
    scene.camera.viewportWidth = scene.camera.viewportHeight = 128;
    scene.camera.farPlane = 100;
    auto model = *graphics::ModelBuilder(textures).build(*body);
    auto& mesh = model.meshes.at(0);
    mesh.jointCount = 1;
    mesh.influences.resize(mesh.vertices.size());
    for (std::size_t i = 3; i < mesh.influences.size(); ++i) mesh.influences[i].weights[0] = 1;
    scene.objects.push_back({.model=render::RenderModel::create(std::move(model))});
    auto& actor = scene.objects.front();
    const auto check = [&](unsigned slot, float depth) {
        const auto pixel = render::SoftwareRenderer{}.render(scene);
        CHECK(pixel.depth().at(64,64) == Catch::Approx(depth));
        for (const auto projection : {PickingProjection::SoftwarePreview,PickingProjection::OpenGLPreview}) {
            const auto hit = ScenePicker{}.pick(scene,64.5f,64.5f,projection);
            REQUIRE(hit);
            CHECK(hit->depth == Catch::Approx(depth));
            const auto face = npcSurface(*body,scene,*hit);
            REQUIRE(face);
            CHECK(face->slot == slot);
            CHECK(face->modelId == 0);
            CHECK(face->meshIndex == 0);
            CHECK(face->faceIndex == (slot ? 1 : 0));
            CHECK(face->combinedFace == (slot ? 2 : 0));
            CHECK(face->materialIndex == (slot ? 1 : 0));
            CHECK(face->alpha == (slot ? 64 : 0));
            CHECK_FALSE(npcSurface(*body,scene,*hit,1));
        }
    };
    check(1,5);
    actor.pose = render::Pose::create(actor.model,{{.palette={math::Mat4::translation({4,0,0})}}});
    check(0,8);
    CHECK_FALSE(npcSurface(*body,scene,{0,0,1,0}));
    CHECK_FALSE(npcSurface(*body,scene,{0,1,0,0}));
    CHECK_FALSE(npcSurface(*body,scene,{0,0,120,0}));
    CHECK_FALSE(ScenePicker{}.pick(scene,128,0,PickingProjection::SoftwarePreview));
    actor.model = render::RenderModel::create(*actor.model);
    CHECK_THROWS_AS(ScenePicker{}.pick(scene,64.5f,64.5f,PickingProjection::SoftwarePreview),std::invalid_argument);
}

TEST_CASE("Preview picking respects priority, tied depths, transparency and texture masks",
          "[npc-components][picking]") {
    render::RenderScene scene;
    scene.camera.viewportWidth = scene.camera.viewportHeight = 128;
    render::RenderMesh mesh;
    mesh.vertices = {{{-2,-2,5}},{{2,-2,5}},{{0,2,5}}};
    mesh.indices = {0,1,2,0,1,2};
    mesh.sections = {{0,3,0},{3,3,1}};
    render::RenderModel model{{mesh},{{},{}}};
    const auto pick = [&](PickingProjection projection) {
        scene.objects = {{.model=render::RenderModel::create(model)}};
        const auto hit = ScenePicker{}.pick(scene,64.5f,64.5f,projection);
        REQUIRE(hit);
        return hit->firstIndex;
    };
    CHECK(pick(PickingProjection::SoftwarePreview) == 0);
    CHECK(pick(PickingProjection::OpenGLPreview) == 3);
    model.meshes[0].sections[1].depthBias = -0.01f;
    CHECK(pick(PickingProjection::SoftwarePreview) == 3);
    CHECK(render::SoftwareRenderer{}.render(scene).depth().at(64,64) == Catch::Approx(4.99));
    model.materials[1].alphaMode = render::AlphaMode::Blended;
    model.materials[1].baseColor.w = 0;
    CHECK(pick(PickingProjection::SoftwarePreview) == 0);
    CHECK(pick(PickingProjection::OpenGLPreview) == 0);
    model.materials[1].alphaMode = render::AlphaMode::Masked;
    model.materials[1].baseColor.w = 1;
    model.materials[1].texture = render::Texture::create(1,1,{255,255,255,0});
    CHECK(pick(PickingProjection::SoftwarePreview) == 0);
    CHECK(pick(PickingProjection::OpenGLPreview) == 0);
}
}
