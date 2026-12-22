#include <catch2/catch_test_macros.hpp>

#include "live/PlaytestBridge.h"
#include "session/Validation.h"

#include <future>
#include <thread>

namespace {
using namespace std::chrono_literals;
using namespace eld::forge;
using live::PlaytestBridge;
using Json = nlohmann::json;

LiveReply requestWithPump(PlaytestBridge& bridge, const Json& request, const std::string& agent = "builder") {
    auto reply = std::async(std::launch::async, [&] { return bridge.request(agent, request); });
    while (reply.wait_for(1ms) != std::future_status::ready) bridge.pump();
    return reply.get();
}

const Json Walk{{"op","playtest"},{"action","walk"},{"tab",7},{"x",30},{"y",42},{"id","move-1"},
                {"session","private-token"},{"client","cli"}};
}

TEST_CASE("Playtest requests run on the editor thread and retry once per agent and ID", "[forge][playtest]") {
    PlaytestBridge bridge;
    std::thread::id thread;
    std::string owner;
    Json body;
    int count = 0;
    bridge.setHandler([&](const std::string& agent, const Json& command) {
        thread = std::this_thread::get_id();
        owner = agent;
        body = command;
        return LiveReply{{{"ok",true},{"sequence",++count}},{}};
    });

    const auto first = requestWithPump(bridge, Walk);
    CHECK(thread == std::this_thread::get_id());
    CHECK(owner == "builder");
    CHECK(body == Json{{"action","walk"},{"tab",7},{"x",30},{"y",42}});
    CHECK(first.document.at("request_id") == "move-1");
    CHECK(first.document.at("sequence") == 1);

    CHECK(bridge.request("builder", Walk).document == first.document);
    auto changed = Walk;
    changed["x"] = 31;
    CHECK_THROWS_AS(bridge.request("builder", changed), ForgeError);
    CHECK(requestWithPump(bridge, Walk, "second").document.at("sequence") == 2);
    CHECK(owner == "second");
}

TEST_CASE("Playtest captures are fresh and do not occupy mutation receipts", "[forge][playtest]") {
    PlaytestBridge bridge;
    std::uint8_t image = 0;
    bridge.setHandler([&](const auto&, const auto&) {
        return LiveReply{{{"ok",true}}, {++image}};
    });
    const Json capture{{"action","capture"},{"tab",7}};
    CHECK(requestWithPump(bridge, capture).attachment == std::vector<std::uint8_t>{1});
    CHECK(requestWithPump(bridge, capture).attachment == std::vector<std::uint8_t>{2});
}

TEST_CASE("Timed out or stopped playtest requests cannot run later", "[forge][playtest]") {
    PlaytestBridge bridge(2ms);
    CHECK_THROWS_AS(bridge.request("builder", Walk), ForgeError);
    bool ran = false;
    bridge.setHandler([&](const auto&, const auto&) {
        ran = true;
        return LiveReply{{{"ok",true}},{}};
    });
    CHECK_THROWS_AS(bridge.request("builder", Walk), ForgeError);
    bridge.pump();
    CHECK_FALSE(ran);
    auto request = std::async(std::launch::async, [&] { return bridge.request("builder", Walk); });
    bridge.stop();
    bridge.pump();
    CHECK_THROWS_AS(request.get(), ForgeError);
    CHECK_FALSE(ran);
}

TEST_CASE("An in-progress playtest action reports uncertainty and retains the eventual receipt", "[forge][playtest]") {
    PlaytestBridge bridge(250ms, 10ms);
    std::future<LiveReply> outstanding;
    int executions = 0;
    bridge.setHandler([&](const auto&, const auto&) {
        ++executions;
        // Keep the handler busy through the reply deadline on purpose.
        outstanding.wait_for(2s);
        return LiveReply{{{"ok",true},{"tab",7}},{}};
    });
    outstanding = std::async(std::launch::async, [&] { return bridge.request("builder", Walk); });
    while (outstanding.wait_for(1ms) != std::future_status::ready) bridge.pump();
    const auto interim = outstanding.get();
    CHECK(interim.document.at("in_progress") == true);
    CHECK(interim.document.at("request_id") == "move-1");
    CHECK(bridge.request("builder", Walk).document.at("tab") == 7);
    CHECK(executions == 1);
}

TEST_CASE("Playtest command errors return to the sender and leave the pump available", "[forge][playtest]") {
    PlaytestBridge bridge;
    int executions = 0;
    bridge.setHandler([&](const auto&, const auto&) {
        if (++executions == 1) throw std::invalid_argument("blocked tile");
        return LiveReply{{{"ok",true}},{}};
    });
    CHECK_THROWS_AS(bridge.request("builder", {{"action","walk"}}), ForgeError);
    CHECK_THROWS_AS(bridge.request("builder", {{"action","list"},{"agent","spoof"}}), ForgeError);
    CHECK_THROWS_AS(bridge.request("builder", {{"action","inspect"},{"input",Json::array()}}), ForgeError);
    CHECK_THROWS_AS(bridge.request("builder", {{"action","list"},{"junk",std::string(4097,'x')}}), ForgeError);
    CHECK_THROWS_AS(requestWithPump(bridge, Walk), std::invalid_argument);
    CHECK_THROWS_AS(bridge.request("builder", Walk), std::invalid_argument);
    CHECK(requestWithPump(bridge, {{"action","list"}}).document.at("ok") == true);
    CHECK(executions == 2);
}
