#include <chrono>
#include <exception>
#include <thread>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include "../support/CacheFixture.h"
#include "archive/ArchiveHashes.h"
#include "archive/ArchiveWriter.h"
#include "editor/FollowSession.h"
#include "live/LiveService.h"
#include "live/LiveWorkspace.h"
#include "observation/LiveObservation.h"

namespace {
using namespace eld;
using namespace eld::elforge;
using namespace std::chrono_literals;

TEST_CASE("Hosted observation sees takeover and handback without moving a detached view",
          "[integration][sockets][handoff][workspace-follow]") {
    test::CacheFixture cache;
    using archive::hashName;
    auto config = cache.cache().open(eld::cache::IndexId::Config);
    constexpr auto raw = binary::CompressionType::None;
    for (int id = 0; id < 5; ++id) REQUIRE(config.create({{0},raw}) == id);
    const archive::ArchiveWriter metadata{{{hashName("model_version"),{}},{hashName("model_crc"),{}},
                                           {hashName("model_index"),{}}}};
    REQUIRE(config.create({metadata.serialize(),raw}) == 5);
    REQUIRE(config.create({archive::ArchiveWriter{}.serialize(),raw}) == 6);
    test::TemporaryDirectory state{"eldoria-follow"};
    const auto socket = state.path() / "forge.sock";
    forge::LiveServiceHost host({cache.root(),state.path(),socket,"builder",{}});
    std::string editor, builder;
    host.access([&](auto& workspace) {
        editor = workspace.localEditorSession();
        builder = workspace.run({{"op","join"},{"agent","builder"}}).at("session");
        const auto opened = workspace.run({{"session",builder},{"op","open"},{"id","open"},
            {"draft","shape"},{"target",{{"type","new_model"}}}});
        INFO(opened.dump());
        REQUIRE(opened.at("ok") == true);
    });

    std::exception_ptr failure;
    std::jthread service([&](std::stop_token stop) {
        try { host.run(stop); } catch (...) { failure = std::current_exception(); }
    });
    {
        LiveObservation stream(socket);
        LiveObservationSnapshot observed;
        const auto awaitSnapshot = [&](const auto& ready) {
            const auto until = std::chrono::steady_clock::now() + 5s;
            do {
                stream.readChanges(observed);
                if (observed.error.empty() && ready()) return true;
                std::this_thread::sleep_for(10ms);
            } while (std::chrono::steady_clock::now() < until);
            return false;
        };
        FollowSession follow;
        REQUIRE(awaitSnapshot([&] { return observed.mostRecent("builder") != nullptr; }));
        const auto& visible = *observed.mostRecent("builder")->draft;
        REQUIRE(visible.name == "shape");
        REQUIRE(visible.generation == 0);
        REQUIRE(visible.revision == 0);
        const auto firstEvent = observed.event;
        const auto transfer = [&](const std::string& recipient, std::uint64_t expected) {
            host.access([&](auto& workspace) {
                const auto status = workspace.status();
                const auto claim = FollowAuthority::displayed("model/shape","shape",status.at("drafts").at("shape"));
                REQUIRE(claim.generation == expected);
                const auto result = workspace.run(claim.request(editor,status.at("change"),recipient));
                REQUIRE(result.at("ok") == true);
                CHECK(result.at("generation") == expected + 1);
            });
        };
        transfer("",0);
        follow.detach();
        REQUIRE(awaitSnapshot([&] { return observed.event > firstEvent && !observed.mostRecent(); }));
        transfer("builder",1);
        REQUIRE(awaitSnapshot([&] {
            const auto* author = observed.mostRecent();
            return author && author->draft->generation == 2;
        }));
        CHECK_FALSE(follow.ready(observed.refreshId));
        follow.resume(stream.refresh());
        CHECK_FALSE(follow.ready(observed.refreshId));
        REQUIRE(awaitSnapshot([&] { return follow.ready(observed.refreshId); }));
        REQUIRE(observed.mostRecent());
        CHECK(observed.mostRecent()->name == "builder");
        CHECK(observed.mostRecent()->draft->revision == 2);
    }
    service.request_stop();
    service.join();
    if (failure) std::rethrow_exception(failure);
}
}
