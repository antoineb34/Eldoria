#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include "../support/CacheFixture.h"
#include "image/ImageSession.h"
#include "live/ToolInspection.h"
#include "model/ModelOperations.h"
#include "publication/CompileOptions.h"

namespace {
using namespace eld::forge;
using Json = nlohmann::json;

TEST_CASE("Geometry pages expose stable corner order, assignments and selection IDs", "[forge][model-tools]") {
    ModelDraft draft;
    const auto blank = live::inspectGeometry(draft,Json::object());
    CHECK(blank["mesh"].is_null());
    CHECK(blank["faces"].empty());
    apply(draft, AddPrimitive{PrimitiveKind::Plane,"Sheet"});
    apply(draft, SelectGeometry{"top",std::string("Sheet"),ElementKind::Face,AllGeometry{}});
    apply(draft, ProjectFaceUvs{"top",1,16});
    apply(draft, CreateModelMaterial{"Ochre",{1,0.5,0}});
    apply(draft, AssignModelMaterial{"top",std::string("Ochre")});
    const auto& mesh = draft.document.meshes.front();
    const auto page = live::inspectGeometry(draft,{{"mesh",mesh.id},{"selection","top"},{"limit",1}});
    CHECK(page.at("next_offset") == 1);
    CHECK(page.at("vertices").size() == 1);
    CHECK(page.at("counts").at("vertices") == mesh.vertices.size());
    CHECK(page.at("selected_ids") == Json::array({mesh.faces.front().id}));
    const auto& face = page.at("faces").at(0);
    CHECK(face.at("material") == draft.document.materials.back().id);
    for (std::size_t i = 0; i < mesh.faces.front().corners.size(); ++i) {
        const auto& c = mesh.faces.front().corners[i];
        CHECK(face.at("vertices").at(i) == c.vertex);
        CHECK(face.at("edges").at(i) == c.edge);
        CHECK(face.at("corners").at(i) == c.id);
        CHECK(face.at("uv").at(i) == Json::array({c.uv->x,c.uv->y}));
    }
    const auto next = live::inspectGeometry(draft,{{"offset",1}});
    CHECK(next.at("vertices").at(0).at("id") == mesh.vertices[1].id);
    CHECK(next.at("next_offset").is_null());
    CHECK_THROWS_AS(live::inspectGeometry(draft,{{"mesh",0}}),ForgeError);
    CHECK_THROWS_AS(live::inspectGeometry(draft,{{"selection","missing"}}),ForgeError);
    CHECK_THROWS_AS(live::inspectGeometry(draft,{{"limit",257}}),ForgeError);
    CHECK_THROWS_AS(live::inspectGeometry(draft,{{"limit",0}}),ForgeError);
}

TEST_CASE("Pixel reads report row-major mask bits and can sample a sibling without changing frames",
          "[forge][pixel-tools][sprite-tools]") {
    const eld::test::CacheFixture cache;
    ImageSession session(cache.cache(),BlankImage{4,3,{0,20,40,255},
        NewSprite{eld::assets::image::SpriteArchive::Media,"tiles.dat"}});
    session.execute(ImageCommand{ImageOperation{DuplicateFrame{}}});
    session.execute(ImageCommand{Selection{"middle",Rectangle{{1,1},2,1}}});
    session.execute(ImageCommand{ImageOperation{Fill{"middle",{100,110,120,255}}}});
    const auto read = live::inspectPixels(session,{{"x",1},{"width",3},{"height",2},{"selection","middle"}});
    CHECK(read["bits"] == "000110");
    CHECK(read["selections"]["middle"]["bounds"] == Json::array({1,1,2,1}));
    CHECK(read["pixels"][3] == Json::array({100,110,120,255}));
    const auto other = live::inspectPixels(session,{{"frame",1},{"x",1},{"y",1}});
    CHECK(other["pixels"][0] == Json::array({0,20,40,255}));
    CHECK(other["active_frame"] == 0);
    CHECK(other["frame_count"] == 2);
    CHECK(other["selections"].empty());
    CHECK_THROWS_AS(live::inspectPixels(session,{{"frame",1},{"selection","middle"}}),ForgeError);
    CHECK_THROWS_AS(live::inspectPixels(session,{{"frame",2}}),ForgeError);
    CHECK_THROWS_AS(live::inspectPixels(session,{{"x",1},{"width",UINT32_MAX}}),ForgeError);
    CHECK_THROWS_AS(live::inspectPixels(session,{{"width",0}}),ForgeError);
    CHECK(session.activeFrame() == 0);
    REQUIRE(session.undo());
    CHECK(session.draft().pixels[5] == eld::graphics::Rgba{0,20,40,255});
}

TEST_CASE("Native inspection uses explicit conversion choices and preserves editable pixels",
          "[forge][pixel-tools]") {
    const eld::test::CacheFixture cache;
    ImageSession session(cache.cache(),BlankImage{65,64,{5,10,20,90},NewTexture{}});
    CHECK_THROWS_AS(live::inspectPixels(session,{{"width",65},{"height",64}}),ForgeError);
    CHECK(live::inspectPixels(session,{{"width",64},{"height",64}})["pixels"].size() == 4096);
    CHECK_THROWS(live::inspectPalette(session,Json::object()));
    const Json settings{{"alpha_threshold",128},{"discard_transparent_rgb",true}};
    const auto preview = live::inspectPalette(session,settings);
    CHECK(preview["transparency_changes"].get<unsigned>() > 0);
    CHECK(preview["palette"] == session.compile(readImageOptions(settings)).image.palette);
    CHECK(session.draft().pixels[0].alpha == 90);
    CHECK_FALSE(session.undo());
    CHECK_THROWS_AS(readImageOptions({{"alpha_threshold",256}}),ForgeError);
    CHECK_THROWS_AS(readImageOptions({{"discard_transparent",true}}),ForgeError);
    CHECK_THROWS_AS(readModelOptions({{"max_uv_error",-0.25}}),ForgeError);
    CHECK_THROWS_AS(readModelOptions({{"quantize",true}}),ForgeError);
    CHECK_FALSE(readModelOptions(Json::object()).dropNonNativeAttributes);
}
}
