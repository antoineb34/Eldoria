#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include "observation/LiveObservation.h"

namespace {

using namespace eld::elforge;
using Json = nlohmann::json;

Json status(unsigned event, std::initializer_list<unsigned> available = {}) {
    auto events = Json::array();
    for (const auto id : available)
        events.push_back({{"event",id},{"type","workspace"}});
    const auto draft = [](const char* owner) {
        return Json{{"target",{{"type","definition"},{"family","npc"},{"id",27u}}},
                    {"revision",8u},{"preview_revision",20u},{"generation",2u},
                    {"working_area",nullptr},{"owner",owner},{"delivered",false},{"shared",true}};
    };
    return {{"ok",true},{"version",1},{"world_builder","map"},{"event",event},
        {"local_editor","editor"},{"events",events},{"operations",Json::array()},
        {"drafts",{{"first",draft("map")},{"second",draft("smith")},{"human",draft("editor")}}},
        {"agents",Json::array({
            {{"agent","map"},{"connected",true},{"active_draft","first"},{"last_change",2u}},
            {{"agent","smith"},{"connected",true},{"active_draft","second"},{"last_change",5u}},
            {{"agent","editor"},{"connected",true},{"active_draft","human"},{"last_change",8u}}
        })}};
}

TEST_CASE("A missing event range or disconnected observer requires a fresh workspace snapshot",
          "[observation][workspace-follow]") {
    LiveObservationFeed stream;
    REQUIRE(stream.request(0).at("op") == "status");
    const auto first = stream.receive(status(3,{2,3}),0);
    REQUIRE(first);
    CHECK(first->event == 3);
    CHECK(first->resyncEpoch == 1);
    const auto watch = stream.request(0);
    CHECK(watch.at("op") == "events");
    CHECK(watch.at("after") == 3);
    CHECK_FALSE(watch.contains("session"));
    const auto batch = stream.receive(status(5,{4,5}),0);
    REQUIRE(batch);
    CHECK(batch->resyncEpoch == first->resyncEpoch);
    CHECK(stream.request(0).at("after") == 5);
    CHECK_FALSE(stream.receive(status(8,{7,8}),0));
    CHECK(stream.request(0).at("op") == "status");
    const auto refreshed = stream.receive(status(8,{7,8}),0);
    REQUIRE(refreshed);
    CHECK(refreshed->resyncEpoch == 2);
    CHECK_FALSE(stream.receive(status(9),0));
    REQUIRE(stream.receive(status(9),0));
    CHECK_FALSE(stream.receive(status(1,{1}),0));
    const auto restarted = stream.receive(status(1),0);
    REQUIRE(restarted);
    CHECK(restarted->event == 1);
    stream.disconnected();
    CHECK(stream.request(0).at("op") == "status");
    const auto connected = stream.receive(status(1),0);
    REQUIRE(connected);
    CHECK(connected->resyncEpoch == restarted->resyncEpoch+1);
    CHECK(stream.request(1).at("op") == "status");
    const auto resumed = stream.receive(status(2),1);
    REQUIRE(resumed);
    CHECK(resumed->refreshId == 1);
    CHECK(resumed->resyncEpoch == connected->resyncEpoch+1);
    CHECK(stream.request(1).at("after") == 2);
    auto idle = status(2);
    idle["errors"] = Json::array({{{"type","error"},{"agent","smith"},{"event",2},{"message","Conflict"}}});
    const auto later = stream.receive(idle,1);
    REQUIRE(later);
    REQUIRE(later->mostRecent());
    const auto& activity = later->mostRecent()->activity;
    REQUIRE(activity.size() == 1);
    CHECK(activity.front().sourceEvent == 2);
    CHECK(activity.front().diagnostic == "Conflict");
}

TEST_CASE("Remote observation follows an active author and skips drafts taken over locally",
          "[observation][workspace-follow]") {
    LiveObservationFeed stream;
    auto reply = status(1);
    auto state = stream.receive(reply,0);
    REQUIRE(state);
    REQUIRE(state->mostRecent());
    const auto& chosen = *state->mostRecent();
    CHECK(chosen.name == "smith");
    REQUIRE(state->mostRecent("map"));
    CHECK(state->mostRecent("map")->name == "map");
    CHECK_FALSE(state->mostRecent("editor"));
    CHECK_FALSE(state->mostRecent("missing"));
    REQUIRE(chosen.draft);
    CHECK(chosen.draft->generation == 2);
    CHECK(chosen.draft->owner == "smith");
    CHECK(chosen.draft->shared);
    CHECK(chosen.draft->revision == 8);
    CHECK(chosen.draft->previewRevision == 20);
    CHECK(chosen.draft->hasAppearance());
    reply["drafts"]["second"]["owner"] = "editor";
    reply["drafts"]["second"]["generation"] = 3u;
    state = stream.receive(reply,0);
    REQUIRE(state->mostRecent());
    CHECK(state->mostRecent()->name == "map");
    reply["drafts"]["first"]["delivered"] = true;
    CHECK_FALSE(stream.receive(reply,0)->mostRecent());
    reply["drafts"]["first"]["delivered"] = false;
    reply["agents"][0]["connected"] = false;
    CHECK_FALSE(stream.receive(reply,0)->mostRecent());
    reply["agents"][0]["connected"] = true;
    reply["agents"][0]["active_draft"] = nullptr;
    CHECK_FALSE(stream.receive(reply,0)->mostRecent());
}

TEST_CASE("Follow an agent on their reserved region of a locally owned world",
          "[observation][workspace-follow]") {
    LiveObservationFeed stream;
    auto reply = status(2);
    auto& draft = reply["drafts"]["first"];
    draft["target"] = {{"type","world"},{"regions",{257,258}}};
    draft["owner"] = "editor";
    draft["shared"] = false;
    draft["reservations_enabled"] = true;
    draft["reservations"] = {{"257","map"},{"258","editor"}};
    auto state = stream.receive(reply,0);
    const auto* builder = state->mostRecent("map");
    REQUIRE(builder);
    CHECK(builder->draft->workingController == "map");
    draft["owner"] = "map";
    draft["working_area"] = {{"x",70},{"y",132},{"plane",0}};
    CHECK_FALSE(stream.receive(reply,0)->mostRecent("map"));
    draft["reservations_enabled"] = false;
    state = stream.receive(reply,0);
    REQUIRE(state->mostRecent("map"));
    CHECK(state->mostRecent("map")->draft->workingController.empty());
}

}
