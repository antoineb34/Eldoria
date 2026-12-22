#include <fstream>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include "../support/CacheFixture.h"
#include "animation/FrameEncoder.h"
#include "archive/ArchiveHashes.h"
#include "archive/ArchiveWriter.h"
#include "assets/model/ModelDecoder.h"
#include "binary/ByteWriter.h"
#include "definition/npc/NpcEncoder.h"
#include "definition/sequence/SequenceEncoder.h"
#include "graphics/image/PngReader.h"
#include "live/NpcInspection.h"
#include "model/ModelSession.h"
#include "publication/CacheFingerprint.h"
#include "session/Validation.h"

namespace {
using namespace eld;
using namespace eld::forge;
using Json = nlohmann::json;
using Bytes = std::vector<std::uint8_t>;

assets::model::Model triangle(float depth, std::uint8_t skin, std::uint16_t color) {
    assets::model::Model result;
    result.vertices = {{-4,4,depth,skin},{4,4,depth,skin},{0,-4,depth,skin}};
    result.faces = {{.a=0,.b=1,.c=2,.color=color}};
    return result;
}

struct PosedNpc {
    test::CacheFixture source;
    const cache::Cache cache = source.cache();
    std::string fingerprint;

    PosedNpc() {
        REQUIRE(std::ofstream(source.root() / ".asset-pipeline-copy"));
        auto config = cache.open(cache::IndexId::Config);
        const auto raw = binary::CompressionType::None;
        REQUIRE(config.create({{0},raw}) == 0);
        REQUIRE(config.create({{0},raw}) == 1);

        using archive::hashName;
        archive::ArchiveWriter definitions;
        const auto add = [&](const std::string& family, const std::vector<Bytes>& records) {
            binary::ByteWriter data,index;
            data.writeU16(records.size());
            index.writeU16(records.size());
            for (const auto& record : records) {
                data.writeBytes(record);
                index.writeU16(record.size());
            }
            definitions.add({hashName(family+".dat"),data.takeData()});
            definitions.add({hashName(family+".idx"),index.takeData()});
        };
        npc::NpcDefinition first, second;
        first.name = "Scout";
        first.modelIds = {0,0,1};
        first.headModelIds = {0};
        first.recolors = {{100,235}};
        second.name = "Baker";
        second.modelIds = {0};
        add("npc",{npc::NpcEncoder{}.encode(first),npc::NpcEncoder{}.encode(second)});
        for (const auto* family : {"loc","obj","idk","spotanim"}) add(family,{});
        sequence::SequenceDefinition move;
        move.frames = {{7,{},1},{8,{},2}};
        add("seq",{sequence::SequenceEncoder{}.encode(move)});
        REQUIRE(config.create({definitions.serialize(),raw}) == 2);
        REQUIRE(config.create({{0},raw}) == 3);
        REQUIRE(config.create({{0},raw}) == 4);
        const archive::ArchiveWriter metadata{{{hashName("model_version"),{}},{hashName("model_crc"),{}},
                                               {hashName("model_index"),{}}}};
        REQUIRE(config.create({metadata.serialize(),raw}) == 5);
        REQUIRE(config.create({archive::ArchiveWriter{}.serialize(),raw}) == 6);

        assets::model::ModelStore models(cache);
        REQUIRE(models.create(triangle(20,0,100)) == 0);
        REQUIRE(models.create(triangle(16,1,480)) == 1);
        assets::animation::FrameSet frames;
        frames.skeleton.slots = {{assets::animation::TransformType::Translate,{1}}};
        frames.frames = {{7,1,{}},{8,1,{{0,6,0,0}}}};
        REQUIRE(cache.open(cache::IndexId::Animations).create({assets::animation::FrameEncoder{}.encode(frames),raw}) == 0);
        fingerprint = cacheFingerprint(source.root());
    }

    Json inspect(Json args, const live::NpcOverrideMap& overrides = {}) const {
        args["id"] = 0;
        const auto it = overrides.find(0);
        const graphics::NpcModelOverrides empty;
        return live::inspectNpc(cache,args,10,fingerprint,it == overrides.end() ? empty : it->second,&overrides);
    }
};

TEST_CASE("Headless NPC inspection resolves repeated references, dialogue heads, private copies and model bytes",
          "[npc-components][forge][inspection]") {
    const PosedNpc fixture;
    const Json request{{"slot",1u},{"face",0u},{"native",true},{"uses",true}};
    const auto response = fixture.inspect(request);
    REQUIRE(response.at("components").size() == 3);
    const auto& selected = response.at("selection");
    CHECK(selected.at("slot") == 1);
    CHECK(selected.at("model") == 0);
    CHECK(selected.at("combined_face") == 1);
    CHECK(selected.at("native_color") == 100);
    CHECK(selected.at("color") == 235);
    CHECK(selected.at("draft").is_null());
    CHECK(selected.at("editable").at("face").is_number_unsigned());
    CHECK(selected.at("editable").at("material").is_number_unsigned());
    const auto& uses = response.at("uses");
    CHECK(uses.at("coverage") == "partial");
    REQUIRE(uses.at("usages").size() == 4);
    CHECK(uses.at("usages")[1].at("slot") == 1);
    CHECK(uses.at("usages")[2].at("part") == "head");
    CHECK(uses.at("usages")[3].at("name") == "Baker");
    const auto head = fixture.inspect({{"slot",0u},{"part","head"}});
    CHECK(head.at("components").size() == 1);
    CHECK(head.at("selection").at("part") == "head");
    CHECK(head.at("pose_id") != response.at("pose_id"));
    const auto bytes = response.at("native").at("bytes").get<Bytes>();
    CHECK(assets::model::ModelDecoder{}.decode(bytes) == triangle(20,0,100));
    const ModelSession session(fixture.cache,StoredModel{0});
    CHECK(live::modelNative(session,Json::object()).at("bytes") == bytes);

    live::NpcOverrideMap copies;
    copies[0][{false,1}] = {"private",std::make_shared<const assets::model::Model>(triangle(20,0,320))};
    const auto changed = fixture.inspect(request,copies);
    CHECK(changed.at("selection").at("model") == 0);
    CHECK(changed.at("selection").at("draft") == "private");
    CHECK(changed.at("selection").at("color") == 320);
    CHECK(changed.at("uses").at("usages").size() == 3);
    CHECK(changed.at("native").at("bytes") != bytes);
    CHECK(fixture.inspect({{"slot",0u},{"face",0u}},copies).at("selection").at("color") == 235);
    // A different workspace may have the same revision and bounds but another finish.
    auto stale = request;
    stale["pose_id"] = changed.at("pose_id");
    copies[0][{false,1}].model = std::make_shared<const assets::model::Model>(triangle(20,0,321));
    CHECK_THROWS_AS(fixture.inspect(stale,copies),ForgeError);
    const auto page = fixture.inspect({{"slot",1u},{"uses",true},{"limit",1u}});
    CHECK(page.at("uses").at("truncated") == true);
    CHECK(page.at("uses").at("next_first").is_null());
    const auto outside = fixture.inspect({{"slot",1u},{"uses",true},{"first",1024u}});
    CHECK(outside.at("uses").at("usages").size() == 3);
    CHECK(outside.at("uses").at("next_first") == 2048);
    CHECK(cacheFingerprint(fixture.source.root()) == fixture.fingerprint);
}

TEST_CASE("Pixel picking and PNG capture use the same posed NPC and reject stale inputs",
          "[npc-components][forge][inspection][pose]") {
    const PosedNpc fixture;
    Json args{{"sequence",0u},{"frame",0u},{"preview",true},{"x",48u},{"y",48u},
              {"capture",{{"width",96u},{"height",96u},{"view","explicit"},
                          {"position",{0,0,0}},{"rotation_radians",{0,0,0}}}}};
    const auto initial = fixture.inspect(args);
    REQUIRE(initial.at("selection").at("model") == 1);
    CHECK(initial.at("selection").at("slot") == 2);
    CHECK(initial.at("pose").at("frame_id") == 7);
    const auto before = graphics::PngReader{}.read(initial.at("png").get_binary());
    REQUIRE(before.width == 96);
    REQUIRE(before.height == 96);
    args["pose_id"] = initial.at("pose_id");
    args["slot"] = 2u;
    args["face"] = 0u;
    CHECK(fixture.inspect(args).at("selection") == initial.at("selection"));
    const auto conflict = [&](const Json& request) {
        try {
            fixture.inspect(request);
            FAIL("Expected stale input to be rejected");
        } catch (const ForgeError& issue) {
            CHECK(issue.kind() == ErrorKind::Conflict);
        }
    };
    args["slot"] = 0u;
    conflict(args); // This occurrence is hidden by the nearer model.
    args.erase("slot");
    args.erase("face");
    args["project_revision"] = 9u;
    conflict(args);
    args["project_revision"] = 10u;
    args["capture"]["height"] = 95u;
    conflict(args);
    args["capture"]["height"] = 96u;
    args["frame"] = 1u;
    conflict(args);
    args.erase("pose_id");
    const auto moved = fixture.inspect(args);
    REQUIRE(moved.at("selection").at("model") == 0);
    CHECK(moved.at("selection").at("slot") == 0);
    CHECK(moved.at("pose").at("frame_id") == 8);
    const auto after = graphics::PngReader{}.read(moved.at("png").get_binary());
    CHECK(after.pixels.at(48*96+48) != before.pixels.at(48*96+48));
    CHECK(moved.at("pose_id") != initial.at("pose_id"));
    args["x"] = 0u;
    args["y"] = 0u;
    CHECK(fixture.inspect(args).at("selection").is_null());
    args["x"] = 96u;
    CHECK_THROWS_AS(fixture.inspect(args),ForgeError);
    CHECK_THROWS_AS(fixture.inspect({{"slot",0u},{"face",5u}}),ForgeError);
    CHECK_THROWS_AS(fixture.inspect({{"part","equipment"}}),ForgeError);
    CHECK_THROWS_AS(fixture.inspect({{"frame",0u}}),ForgeError);
    CHECK_THROWS_AS(fixture.inspect({{"sequence",0u},{"frame",2u}}),ForgeError);
    CHECK_THROWS_AS(fixture.inspect({{"x",0u}}),ForgeError);
    CHECK_THROWS_AS(fixture.inspect({{"face",0u}}),ForgeError);
    CHECK_THROWS_AS(fixture.inspect({{"capture",{{"region",1u}}}}),ForgeError);
    CHECK_THROWS_AS(fixture.inspect({{"native",true}}),ForgeError);
    CHECK_THROWS_AS(fixture.inspect({{"slot",1u},{"uses",true},{"limit",0u}}),ForgeError);
}
}
