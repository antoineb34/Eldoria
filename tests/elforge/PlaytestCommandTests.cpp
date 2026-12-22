#include <catch2/catch_test_macros.hpp>

#include "play/PlaytestCommand.h"
#include "session/Validation.h"

namespace {
using namespace eld::elforge;
using Json = nlohmann::json;
using eld::forge::ForgeError;
}

TEST_CASE("Agent launches use explicit complete coordinates or one gameplay NPC", "[playtest]") {
    auto cmd = PlaytestCommand::parse({{"action","start"}});
    CHECK_FALSE(cmd.working);
    CHECK(cmd.previewId == 0);
    CHECK(PlaytestCommand::parse({{"action","start"},{"working",true},{"preview_id",19}}).previewId == 19);
    CHECK_FALSE(cmd.spawn);
    CHECK_FALSE(cmd.nearNpc);
    cmd = PlaytestCommand::parse({{"action","start"},{"profile","melee"},{"near_npc",2},{"working",true}});
    CHECK(cmd.working);
    CHECK(cmd.profile == "melee");
    CHECK(cmd.nearNpc == 2);
    cmd = PlaytestCommand::parse({{"action","start"},{"x",0},{"y",16383},{"plane",3}});
    REQUIRE(cmd.spawn);
    CHECK(*cmd.spawn == eld::world::TilePosition{0,16383,3});
    for (const auto* raw : {
        R"({"action":"start","x":123,"y":1})",
        R"({"action":"start","x":16384,"y":0,"plane":0})",
        R"({"action":"start","near_npc":2,"x":50,"y":22,"plane":0})",
        R"({"action":"start","near_npc":4294967296})",
        R"({"action":"start","near_npc":0})",
        R"({"action":"start","profile":"../melee"})",
        R"({"action":"start","working":"true"})",
        R"({"action":"start","publish":true})",
        R"({"action":"start","preview_id":1})",
        R"({"action":"start","working":false,"preview_id":1})",
        R"({"action":"start","working":true,"preview_id":0})",
        R"({"action":"start","working":true,"preview_id":1.25})",
        R"({"action":"camera","tab":1,"orbit_yaw":0.8,"orbit_pitch":0.5})",
        R"({"action":"camera","tab":1,"orbit_yaw":0.8,"orbit_pitch":0.5,"distance":3})",
        R"({"action":"camera","tab":1,"orbit_yaw":0.8,"orbit_pitch":-0.5,"distance":12})",
        R"({"action":"camera","tab":1,"orbit_yaw":"0.8","orbit_pitch":0.5,"distance":12})",
        R"({"action":"camera","tab":1,"orbit_yaw":0.8,"orbit_pitch":0.5,"distance":12,"x":2})",
        R"({"action":"list","agent":"someone"})",
        R"({"action":"inspect","tab":1,"radius":13})",
        R"({"action":"events","tab":1,"since":-1})",
        R"({"action":"capture","tab":1,"file":"server.png"})",
        R"({"action":"attack","tab":1,"npc":2})",
        R"({"action":"attack","tab":1,"npc":2,"generation":1.5})",
        R"({"action":"walk","x":1,"y":2,"tab":-1})",
        R"({"action":"teleport","tab":3})",
        R"({"action":"claim","tab":1})"
    }) {
        INFO(raw);
        REQUIRE_THROWS_AS(PlaytestCommand::parse(Json::parse(raw)), ForgeError);
    }
}

TEST_CASE("Human takeover revokes observation, control and closing immediately", "[playtest]") {
    for (const auto* raw : {
        R"({"action":"walk","tab":41,"x":5,"y":9})",
        R"({"action":"equip","tab":41,"slot":0,"inventory_revision":4})",
        R"({"action":"attack","tab":41,"npc":72,"generation":3})",
        R"({"action":"loot","tab":41,"pile":7})",
        R"({"action":"inspect","tab":41,"radius":12})",
        R"({"action":"capture","tab":41})",
        R"({"action":"camera","tab":41,"orbit_yaw":0.8,"orbit_pitch":0.5,"distance":12})",
        R"({"action":"release","tab":41})",
        R"({"action":"close","tab":41})"
    }) {
        const auto cmd = PlaytestCommand::parse(Json::parse(raw));
        REQUIRE_THROWS_AS(cmd.authorize("codex","another",true,true), ForgeError);
        REQUIRE_THROWS_AS(cmd.authorize("codex","",true,true), ForgeError);
        REQUIRE_NOTHROW(cmd.authorize("codex","codex",true,true));
        if (cmd.submitsInput()) {
            REQUIRE_THROWS_AS(cmd.authorize("codex","codex",false,true), ForgeError);
            REQUIRE_THROWS_AS(cmd.authorize("codex","codex",true,false), ForgeError);
        } else {
            REQUIRE_NOTHROW(cmd.authorize("codex","codex",false,true));
        }
    }
}

TEST_CASE("Playtest event cursors are exclusive and report expired history", "[playtest]") {
    const auto snapshot = Json::parse(R"({"tick":16,"events_since":7,"events":[
        {"tick":8,"sequence":5},{"tick":14,"sequence":6},{"tick":14,"type":"swing"}]})");
    const auto reply = playtestEvents(snapshot,8);
    CHECK(reply.at("tick") == 16);
    CHECK_FALSE(reply.at("truncated").get<bool>());
    CHECK(reply.at("events").size() == 2);
    CHECK(playtestEvents(snapshot,0).at("truncated").get<bool>());
    CHECK(playtestEvents(snapshot,14).at("events").empty());
    CHECK_THROWS_AS(playtestEvents(snapshot,17), ForgeError);
}
