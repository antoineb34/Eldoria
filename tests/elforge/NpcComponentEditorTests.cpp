#include <catch2/catch_test_macros.hpp>

#include "editor/NpcComponentEditor.h"
#include "graphics/model/CompiledFace.h"
#include "graphics/model/ModelCompiler.h"
#include "graphics/model/ModelAttributes.h"
#include "graphics/model/ModelDocumentBuilder.h"

namespace {
using namespace eld;

TEST_CASE("NPC model requests default to a private copy for the clicked occurrence",
          "[elforge][npc-component]") {
    elforge::NpcComponentEditor pick{57,1,304,false,912};
    const auto request = pick.request("session","test");
    CHECK(request.at("op") == "npc_model");
    CHECK(request.at("draft") == "test");
    const auto& arguments = request.at("arguments");
    CHECK(arguments.at("scope") == "private");
    CHECK(arguments.at("id") == 57);
    CHECK(arguments.at("part") == "body");
    CHECK(arguments.at("slot") == 1);
    CHECK(arguments.at("model") == 304);
    CHECK(arguments.at("project_revision") == 912);
    pick.dialogueHead = true;
    pick.shared = true;
    const auto other = pick.request("session","other").at("arguments");
    CHECK(other.at("part") == "head");
    CHECK(other.at("slot") == 1);
    CHECK(other.at("scope") == "shared");
    CHECK(other.at("project_revision") == 912);
}

TEST_CASE("NPC face preselection respects tessellation, instances and stable document IDs",
          "[elforge][npc-component]") {
    assets::model::Model native;
    native.vertices = {{0,0,0},{10,0,0},{10,10,0},{0,10,0}};
    native.faces = {{0,1,2,12},{0,2,3,13}};
    auto document = graphics::ModelDocumentBuilder{}.build(native);
    auto& mesh = document.meshes.front();
    const auto second = graphics::compiledFace(document,1);
    REQUIRE(second);
    CHECK(second->node == document.nodes.front().id);
    CHECK(second->mesh == mesh.id);
    CHECK(second->face == mesh.faces[1].id);
    CHECK(second->material == mesh.faces[1].material);

    // One editable quad emits two native faces. A second instance emits
    // another two even though it references the very same editable polygon.
    mesh.faces.front().corners.push_back({document.allocateId(),mesh.vertices.back().id,0});
    mesh.faces.resize(1);
    graphics::connectFaces(document,mesh);
    graphics::model::Node other{.id=document.allocateId(),.mesh=mesh.id};
    other.transform.position = {12,0,0};
    document.nodes.push_back(other);
    const auto compiled = graphics::ModelCompiler{}.compile(document);
    REQUIRE(compiled.faces.size() == 4);
    for (std::size_t index = 0; index < compiled.faces.size(); ++index) {
        const auto found = graphics::compiledFace(document,index);
        REQUIRE(found);
        CHECK(found->node == document.nodes[index/2].id);
        CHECK(found->mesh == mesh.id);
        CHECK(found->face == mesh.faces.front().id);
        CHECK(found->material == mesh.faces.front().material);
    }
    CHECK_FALSE(graphics::compiledFace(document,compiled.faces.size()));
}

TEST_CASE("Face picker colors survive strict native compilation", "[elforge][npc-component]") {
    assets::model::Model native;
    native.vertices = {{0,0,0},{10,0,0},{10,10,0}};
    native.faces = {{0,1,2,12}};
    auto document = graphics::ModelDocumentBuilder{}.build(native);
    auto& material = document.materials.front();
    material.nativeColor.reset();
    for (const auto& rgb : {math::Vec3{.7f,.7f,.7f}, math::Vec3{.14f,.87f,.91f},
                            math::Vec3{1.f,0.f,0.f}, math::Vec3{0.f,0.f,0.f}}) {
        const auto packed = graphics::quantizeNativeColor(rgb);
        const auto swatch = graphics::expandNativeColor(packed,0);
        material.color = {swatch.x,swatch.y,swatch.z};
        const auto compiled = graphics::ModelCompiler{}.compile(document);
        REQUIRE(compiled.faces.size() == 1);
        CHECK(compiled.faces[0].color == packed);
    }
    CHECK_THROWS_AS(graphics::quantizeNativeColor({-1,0,0}),std::invalid_argument);
}
}
