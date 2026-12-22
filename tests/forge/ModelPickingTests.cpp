#include <numbers>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "model/ModelOperations.h"
#include "model/ModelPicking.h"

namespace {

using namespace eld;
using namespace eld::forge;

render::RenderScene panel() {
    render::RenderModel model;
    model.materials.emplace_back();
    auto& mesh = model.meshes.emplace_back();
    mesh.vertices = {{{-1,-1,0}},{{1,-1,0}},{{1,1,0}},{{-1,1,0}}};
    mesh.indices = {0,1,2,0,2,3};
    mesh.sections = {{0,6,0}};
    mesh.sourceMeshId = 11;
    mesh.sourceFaceIds = {25,25};
    mesh.sourceVertexIds = {44,45,46,47};
    // ID 95 belongs to a different polygon with these two endpoints.
    mesh.sourceEdges = {{91,44,45},{92,45,46},{93,46,47},{94,47,44},{95,44,46}};
    render::RenderScene scene;
    scene.camera.viewportWidth = scene.camera.viewportHeight = 400;
    scene.camera.verticalFov = std::numbers::pi_v<float> / 2;
    scene.objects.push_back({.model=render::RenderModel::create(std::move(model)),
                             .transform={.position={0,0,4}}});
    return scene;
}

TEST_CASE("Hovered polygons and headless picks share face, vertex and boundary edge IDs", "[forge][model-tools]") {
    const auto scene = panel();
    for (const auto& [x,y] : {std::pair{245.5f,246.5f},std::pair{153.5f,155.5f}}) {
        const auto hit = render::ScenePicker{}.pick(scene,x,y,render::PickingProjection::SoftwarePreview);
        REQUIRE(hit);
        const auto hovered = projectModelFace(scene,*hit);
        REQUIRE(hovered);
        CHECK(hovered->mesh == 11);
        CHECK(hovered->face == 25);
        CHECK(hovered->triangles.size() == 2);
        CHECK(hovered->edges.size() == 4);
        for (auto kind : {ElementKind::Vertex,ElementKind::Edge,ElementKind::Face}) {
            const auto point = pickModelElement(scene,*hit,kind,x,y);
            REQUIRE(point);
            CHECK(hovered->pick(kind,x,y) == point);
        }
        CHECK(hovered->pick(ElementKind::Vertex,x,y) == (x > 200 ? 45 : 47));
        CHECK(hovered->pick(ElementKind::Edge,x,y) == (x > 200 ? 91 : 94));
        CHECK_FALSE(hovered->pick(ElementKind::Edge,200,200));
        CHECK_FALSE(hovered->pick(ElementKind::Vertex,x,y,1));
    }
    CHECK_FALSE(projectModelFace(scene,{0,0,6,4}));
    CHECK_FALSE(projectModelFace(scene,{0,1,0,4}));
}

TEST_CASE("Editable sub-element projection follows node pose and the viewport transform", "[forge][model-tools]") {
    auto scene = panel();
    auto& object = scene.objects.front();
    object.transform.position.x = .5f;
    object.pose = render::Pose::create(object.model,{{.rigid=math::Mat4::translation({.5f,0,0})}});
    const auto hit = render::ScenePicker{}.pick(scene,298.5f,247.5f,render::PickingProjection::SoftwarePreview);
    REQUIRE(hit);
    const auto projected = projectModelFace(scene,*hit);
    REQUIRE(projected);
    CHECK(projected->vertices.at(45).x == Catch::Approx(300.f));
    CHECK(projected->pick(ElementKind::Vertex,298.5f,247.5f) == 45);
    CHECK(projected->pick(ElementKind::Edge,298.5f,247.5f) == 92);
    CHECK_FALSE(projected->pick(ElementKind::Vertex,248.5f,247.5f));
}

TEST_CASE("Previewing a connected selection leaves the draft untouched", "[forge][model-tools]") {
    ModelDraft draft;
    apply(draft,AddPrimitive{PrimitiveKind::Cube,"Cube"});
    const auto& mesh = draft.document.meshes.front();
    const SelectGeometry query{"island",mesh.id,ElementKind::Face,ConnectedGeometry{mesh.faces.front().id}};
    const auto selected = queryGeometry(draft.document,query);
    CHECK(draft.selections.empty());
    CHECK(selected.ids.size() == 6);
    apply(draft,query);
    CHECK(draft.selections.at("island").ids == selected.ids);
}

}
