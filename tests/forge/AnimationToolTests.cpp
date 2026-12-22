#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include "animation/AnimationBuilder.h"
#include "animation/ModelAnimator.h"
#include "definition/DefinitionFields.h"
#include "definition/sequence/SequenceEncoder.h"
#include "definition/sequence/SequenceDecoder.h"
#include "explorer/SequenceTimeline.h"
#include "live/AnimationInspection.h"
#include "session/Validation.h"

namespace {
using namespace eld;
using namespace eld::assets::animation;
using Timeline = elforge::SequenceTimeline;
using Edit = Timeline::Edit;
using Json = nlohmann::json;

TEST_CASE("Timeline rows preserve repeated references and submit one native definition change",
          "[animation-tools][forge-animation]") {
    const sequence::SequenceDefinition original{
        .frames = {{3,{},0}, {3,4,6}, {8,{},3}}, .frameStep = 3, .priority = 1
    };
    Timeline editor;
    editor.load(original,1);
    CHECK(editor.primary == 3);
    CHECK(editor.secondary == 4);
    CHECK(editor.cycles == 6);
    const auto reordered = editor.edit(original,Edit::Earlier);
    REQUIRE(reordered);
    CHECK(editor.row == 0);
    CHECK(reordered->frames.at(0) == original.frames.at(1));
    CHECK(reordered->frames.at(1) == original.frames.at(0));
    CHECK(editor.edit(*reordered,Edit::Later) == original);

    const auto shorter = editor.edit(original,Edit::Remove);
    REQUIRE(shorter);
    CHECK(shorter->frames.size() == 2);
    CHECK(shorter->frameStep == 2);
    auto candidate = forge::DefinitionDraft{original};
    const auto fields = forge::definitionFields(forge::DefinitionDraft{*shorter});
    forge::applyDefinitionCommand(candidate,forge::parseDefinitionFields(forge::DefinitionFamily::Sequence,
        {{"frames",fields.at("frames")},{"frameStep",fields.at("frameStep")}}));
    const auto& applied = std::get<sequence::SequenceDefinition>(candidate);
    CHECK(applied == *shorter);
    CHECK(sequence::SequenceDecoder{}.decode(sequence::SequenceEncoder{}.encode(applied)) == applied);
    CHECK(original.frames.size() == 3);
}

TEST_CASE("Sequence timeline enforces native count, optional ID sentinel and loop ranges",
          "[animation-tools][forge-animation]") {
    Timeline editor;
    editor.primary = 65535;
    editor.secondary = 65535;
    CHECK_FALSE(editor.edit({},Edit::Insert));
    editor.secondary = 65534;
    editor.cycles = 65535;
    auto result = editor.edit({},Edit::Insert);
    REQUIRE(result);
    CHECK(result->frames.at(0).primaryFrameId == 65535);
    CHECK(result->frames.at(0).secondaryFrameId == 65534);
    CHECK(result->frames.at(0).duration == 65535);
    editor.cycles = -1;
    CHECK_FALSE(editor.edit(*result,Edit::Replace));
    editor.cycles = 65536;
    CHECK_FALSE(editor.edit(*result,Edit::Replace));
    editor.cycles = 0;
    editor.secondary = -1;
    editor.loopLength = 2;
    CHECK_FALSE(editor.edit(*result,Edit::Loop));
    editor.loopLength = 1;
    result = editor.edit(*result,Edit::Loop);
    REQUIRE(result);
    CHECK(result->frameStep == 1);
    result = editor.edit(*result,Edit::Remove);
    REQUIRE(result);
    CHECK_FALSE(result->frameStep);
    result->frames.resize(255);
    CHECK_FALSE(editor.edit(*result,Edit::Insert));
}

TEST_CASE("Agent sampling follows the native player, including cycle fallbacks and face alpha",
          "[animation-tools][forge-animation]") {
    FrameSet frames;
    frames.skeleton.slots = {{TransformType::Translate,{4}},{TransformType::Alpha,{5}}};
    frames.frames = {{9,0,{}}, {3,3,{{0,2,-4,1},{1,4,0,0}}}};
    const sequence::SequenceDefinition sequence{
        .frames = {{9,{},0},{3,9,0},{9,{},1}}, .frameStep = 2
    };
    assets::model::Model mesh;
    mesh.vertices = {{0,1,2,4},{-1,0,1,4},{-2,2,0,3}};
    mesh.faces = {{.a=0,.b=1,.c=2,.alpha=11,.skin=5}};
    const auto timeline = graphics::AnimationBuilder{}.build(sequence,frames);
    const auto rest = forge::live::sampleAnimation(*timeline,&mesh,{{"time_ms",19}});
    CHECK(rest.at("duration_ms") == 100);
    CHECK(rest.at("primary") == 9);
    CHECK(rest.at("pose").at("alpha") == Json::array({11}));
    const auto moved = forge::live::sampleAnimation(*timeline,&mesh,{{"time_ms",20}});
    CHECK(moved.at("primary") == 3);
    CHECK(moved.at("secondary") == 9);
    CHECK(moved.at("pose").at("alpha") == Json::array({43}));
    CHECK(moved.at("pose").at("vertices") == Json::parse("[[2,-3,3],[1,-4,2],[-2,2,0]]"));
    CHECK(moved.at("transforms").at(0).at("components") == Json::array({2,-4,1}));
    const auto looped = forge::live::sampleAnimation(*timeline,&mesh,{{"time_ms",180},{"loop",true}});
    CHECK(looped == moved);
    const auto page = forge::live::sampleAnimation(*timeline,&mesh,{{"time_ms",20},{"offset",2},{"limit",1}});
    CHECK(page.at("next_offset").is_null());
    CHECK(page.at("pose").at("alpha").empty());
    CHECK(page.at("pose").at("vertices").at(0) == moved.at("pose").at("vertices").at(2));
    CHECK(page.at("timeline").at(0).at("index") == 2);
    CHECK(mesh.vertices[0].x == 0);
    CHECK(mesh.faces[0].alpha == 11);
}

TEST_CASE("Native preview rejects invalid sampling requests before changing any state",
          "[animation-tools][forge-animation]") {
    FrameSet frames;
    frames.skeleton.slots = {{TransformType::Scale,{1}}};
    frames.frames = {{88,1,{{0,128,128,128}}}};
    const auto motion = graphics::AnimationBuilder{}.build(frames);
    for (const auto& args : {Json{{"time_ms",-1}},Json{{"time_ms",1.5}},Json{{"time_ms",1ULL<<54}},
                              Json{{"limit",0}},Json{{"limit",257}},Json{{"loop",1}}}) {
        CHECK_THROWS_AS(forge::live::sampleAnimation(*motion,nullptr,args),forge::ForgeError);
    }
    const assets::model::Model unrelated;
    CHECK_THROWS_AS(forge::live::sampleAnimation(*motion,&unrelated,Json::object()),forge::ForgeError);
    CHECK_THROWS_AS(forge::live::sampleAnimation({},nullptr,Json::object()),forge::ForgeError);
    CHECK(forge::live::sampleAnimation(*motion,nullptr,Json::object()).at("primary") == 88);
}
}
