#include <catch2/catch_test_macros.hpp>

#include "editor/FollowSession.h"

namespace {
using namespace eld::elforge;

TEST_CASE("Manual browsing stays detached across updates and resuming requires a fresh snapshot",
          "[workspace-follow]") {
    FollowSession follow;
    REQUIRE(follow.ready(0));
    follow.preferredAgent = "smith";
    follow.active = FollowDocument{"smith","blade",0,std::nullopt,1};
    follow.key = "forge/shared-model/blade";
    follow.detach();
    REQUIRE_FALSE(follow.active);
    REQUIRE(follow.key.empty());
    REQUIRE_FALSE(follow.ready(12));
    REQUIRE(follow.preferredAgent == "smith");

    follow.resume(13);
    REQUIRE_FALSE(follow.ready(12));
    REQUIRE(follow.ready(13));
    follow.active = FollowDocument{"smith","blade",0,std::nullopt,2};
    follow.release();
    REQUIRE_FALSE(follow.active);
    REQUIRE(follow.ready(14)); // A disconnected agent can become active again.
}

TEST_CASE("World follow picks the working region only inside the active draft","[workspace-follow]") {
    constexpr std::uint16_t west = 0x3231, east = 0x3331;
    const std::vector<std::uint16_t> regions{west,east};
    REQUIRE(followedRegion(regions,std::array{51*64,49*64+63,2}) == east);
    REQUIRE(followedRegion(regions,std::array{52*64,49*64,1}) == west);
    REQUIRE(followedRegion(regions,std::array{-1,0,0}) == west);
    REQUIRE(followedRegion(regions,std::nullopt) == west);
    REQUIRE_FALSE(followedRegion({},std::array{0,0,0}));
}

TEST_CASE("Take over submits the displayed revision and the selected reservation only",
          "[workspace-follow]") {
    nlohmann::json summary{{"owner","builder"},{"revision",12u},{"generation",3u},
        {"reservations_enabled",true},{"reservations",{{"0","sculptor"},{"42","painter"}}}};
    const auto region = FollowAuthority::displayed("map/0","village",summary,0);
    REQUIRE(region.owner == "sculptor");
    summary["revision"] = 15u;
    summary["generation"] = 4u;
    const auto request = region.request("editor-session",81);
    REQUIRE(request.at("op") == "take_over");
    REQUIRE_FALSE(request.contains("assignee"));
    REQUIRE(request.at("draft") == "village");
    REQUIRE(request.at("revision") == 12u);
    REQUIRE(request.at("generation") == 3u);
    REQUIRE(request.at("region") == 0u);

    const auto unreserved = FollowAuthority::displayed("map/7","village",summary,7);
    REQUIRE(unreserved.owner == "builder");
    REQUIRE_FALSE(unreserved.request("editor-session",82).contains("region"));
    summary["reservations_enabled"] = false;
    const auto disabled = FollowAuthority::displayed("map/42","village",summary,42);
    REQUIRE(disabled.owner == "builder");
    REQUIRE_FALSE(disabled.region);
}

TEST_CASE("An explicit handoff names a recipient without changing the displayed authority scope",
          "[workspace-follow]") {
    nlohmann::json summary{{"owner","editor"},{"revision",22u},{"generation",7u},
        {"reservations_enabled",true},{"reservations",{{"42","editor"},{"43","builder"}}}};
    const auto region = FollowAuthority::displayed("map/42","village",summary,42);
    const auto request = region.request("editor-session",95,"painter");
    REQUIRE(request.at("op") == "take_over");
    REQUIRE(request.at("assignee") == "painter");
    REQUIRE(request.at("region") == 42u);
    REQUIRE(request.at("revision") == 22u);
    REQUIRE(request.at("generation") == 7u);
    REQUIRE(request.at("session") == "editor-session");
    REQUIRE(request.at("draft") == "village");

    const auto asset = FollowAuthority::displayed("model/0","blade",summary);
    const auto handback = asset.request("editor-session",96,"smith");
    REQUIRE(handback.at("assignee") == "smith");
    REQUIRE_FALSE(handback.contains("region"));
    REQUIRE_FALSE(asset.request("editor-session",97).contains("assignee"));
}
}
