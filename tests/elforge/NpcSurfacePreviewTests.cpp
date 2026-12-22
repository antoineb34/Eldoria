#include <catch2/catch_test_macros.hpp>

#include "render/backend/software/SoftwareRenderer.h"
#include "render/scene/Pose.h"
#include "viewport/NpcSurfacePreview.h"

namespace {
using namespace eld;
using elforge::NpcSurfacePreview;

struct LayeredNpc {
    assets::model::Model assembled;
    render::RenderModel rendered;

    LayeredNpc() {
        // Two native slots reference the same source face. The foreground
        // triangle covers the center of the larger, more distant triangle.
        assembled.faces.resize(2);
        assembled.faces[0].provenance = assets::model::FaceProvenance{7,0,23,0};
        assembled.faces[1].provenance = assets::model::FaceProvenance{7,0,23,1};
        render::RenderMesh mesh;
        mesh.vertices = {{{-3,-3,6}},{{3,-3,6}},{{0,3,6}},{{-1,-1,4}},{{1,-1,4}},{{0,1,4}}};
        for (auto& vertex : mesh.vertices) vertex.color = {1,0,0,1};
        mesh.indices = {0,1,2,3,4,5};
        mesh.sourceFaceIds = {0,1};
        mesh.sections = {{0,6,0}};
        rendered.meshes.push_back(std::move(mesh));
        rendered.materials.emplace_back();
    }
};

render::Framebuffer draw(const std::shared_ptr<const render::RenderModel>& model) {
    render::RenderScene scene;
    scene.camera.viewportWidth = scene.camera.viewportHeight = 128;
    scene.objects.push_back({.model=model,.pose=render::Pose::create(model,{{}})});
    return render::SoftwareRenderer{}.render(scene);
}

TEST_CASE("NPC hover tints only visible pixels of the requested occurrence", "[npc-components][elforge]") {
    const LayeredNpc npc;
    const auto model = render::RenderModel::create(npc.rendered);
    NpcSurfacePreview preview;
    NpcSurfacePreview::Selection selection{0,false,0,{0.f,1.f,0.f},.5f};
    const auto highlighted = preview.highlight(npc.assembled,model,selection);
    CHECK(highlighted == preview.highlight(npc.assembled,model,selection));
    const auto original = draw(model);
    const auto tinted = draw(highlighted);
    CHECK(original.color().at(64,64).red == 255);
    CHECK(tinted.color().at(64,64).red == 255);
    CHECK(tinted.color().at(64,64).green == 0);
    CHECK(unsigned(original.color().at(64,104).red) >= 254);
    CHECK(unsigned(tinted.color().at(64,104).green) >= 254);
    CHECK(original.depth().at(64,104) == tinted.depth().at(64,104));
    CHECK(original.depth().at(64,64) == tinted.depth().at(64,64));
    selection.slot = 1;
    const auto front = draw(preview.highlight(npc.assembled,model,selection));
    CHECK(front.color().at(64,64).green == 255);
    CHECK(front.color().at(64,104).green == 0);
    selection.dialogueHead = true;
    const auto head = draw(preview.highlight(npc.assembled,model,selection));
    CHECK(head.color().at(64,64).green == 0);
    CHECK(model->meshes[0].vertices[0].color.y == 0.f);
}

TEST_CASE("NPC hover keeps texture masks, priority and unselected material uses intact", "[npc-components][elforge]") {
    LayeredNpc npc;
    auto& material = npc.rendered.materials[0];
    material.texture = render::Texture::create(2,1,{0,0,0,0,0,0,0,255});
    material.alphaMode = render::AlphaMode::Masked;
    npc.rendered.meshes[0].sections[0].depthBias = -.01f;
    const auto model = render::RenderModel::create(npc.rendered);
    NpcSurfacePreview preview;
    const auto tinted = preview.highlight(npc.assembled,model,{0,false,0,{0.f,1.f,0.f},.5f});
    const auto& mesh = tinted->meshes.front();
    REQUIRE(mesh.sections.size()==2);
    CHECK(mesh.sections[0].depthBias == -.01f);
    CHECK(mesh.sections[0].indexCount == 3);
    CHECK(mesh.sections[1].firstIndex == 3);
    CHECK(mesh.sections[1].materialIndex == 0);
    CHECK(tinted->materials.at(0).texture == material.texture);
    const auto& highlighted = tinted->materials.at(mesh.sections[0].materialIndex);
    REQUIRE(highlighted.texture);
    CHECK(highlighted.alphaMode == render::AlphaMode::Masked);
    CHECK(highlighted.texture->rgba[3] == 0);
    CHECK(highlighted.texture->rgba[7] == 255);
    CHECK(highlighted.texture->rgba[5] == 255);
    CHECK(material.texture->rgba[5] == 0);
}
}
