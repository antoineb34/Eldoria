#include <fstream>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include "../support/CacheFixture.h"
#include "archive/ArchiveHashes.h"
#include "archive/ArchiveWriter.h"
#include "command/StagedInput.h"
#include "inspection/WorldInspection.h"
#include "live/LiveWorkspace.h"

namespace {
using namespace eld;
using namespace eld::forge;
using Json = nlohmann::json;
using live::Workspace;
constexpr assets::region::RegionId West = 0x5050, East = 0x5150;

struct Fixture {
    test::CacheFixture source;
    test::TemporaryDirectory state{"eldoria-world-authority"};
    LiveServiceOptions options{source.root(),state.path(),state.path() / "live.sock","builder",{}};

    Fixture() {
        using archive::hashName;
        const auto cache = source.cache();
        auto config = cache.open(cache::IndexId::Config);
        constexpr auto raw = binary::CompressionType::None;
        const archive::ArchiveWriter definitions{{
            {hashName("loc.dat"),{0,1,5,1,0,0,0}}, {hashName("loc.idx"),{0,1,0,5}},
            {hashName("flo.dat"),{0,1,1,0x86,0xa5,0x71,0}}, {hashName("flo.idx"),{0,1,0,5}}
        }};
        for (unsigned id = 0; id < 5; ++id) {
            const auto data = id == 2 ? definitions.serialize() : std::vector<std::uint8_t>{0};
            REQUIRE(config.create({data,raw}) == id);
        }
        const archive::ArchiveWriter maps{{
            {hashName("map_index"),{}}, {hashName("map_version"),{}}, {hashName("map_crc"),{}}
        }};
        REQUIRE(config.create({maps.serialize(),raw}) == 5);
        REQUIRE(config.create({archive::ArchiveWriter{}.serialize(),raw}) == 6);
    }
};

Json town(const Workspace& workspace) {
    return workspace.status().at("drafts").at("town");
}

Json send(Workspace& workspace, const std::string& session, Json request, bool accepted = true) {
    request["session"] = session;
    request["draft"] = "town";
    const auto before = workspace.status().at("drafts");
    if (before.contains("town")) {
        const auto& current = before.at("town");
        if (!request.contains("generation")) request["generation"] = current.at("generation");
        if (request.at("op") == "asset") request["arguments"]["revision"] = current.at("revision");
        else request["revision"] = current.at("revision");
    }
    const auto reply = workspace.run(request);
    INFO(request.at("id").dump() << " returned " << reply.dump());
    REQUIRE(reply.at("ok") == accepted);
    if (!accepted) {
        CHECK(reply.at("category") == "conflict");
        CHECK(workspace.status().at("drafts") == before);
    }
    return reply;
}

std::string openTown(Workspace& workspace) {
    const auto session = workspace.run({{"op","join"},{"agent","builder"}}).at("session").get<std::string>();
    send(workspace,session,{{"op","open"},{"id","open"},{"shared",true},
        {"target",{{"type","world"},{"regions",{West,East}}}}});
    return session;
}

void reserve(Workspace& workspace, const std::string& owner, std::uint16_t region) {
    send(workspace,owner,{{"op","reservations"},{"id","enable"},{"enabled",true}});
    send(workspace,owner,{{"op","reserve_region"},{"id","reserve"},{"region",region},{"assignee","builder"}});
}

Json place(unsigned x) {
    return {{"type","place"},{"definition",0u},{"anchor",{x,5134u,0u}}};
}

Json select(unsigned x, unsigned width) {
    return {{"type","select_locations"},{"save_as","gate"},
            {"area",{{"x",x},{"y",5134u},{"width",width},{"height",1u}}}};
}

Json group(unsigned x) {
    return {{"type","group"},{"group","Gate"},{"selection","gate"},{"origin",{x,5134u,0u}}};
}
}

TEST_CASE("Reservations cover placement identity and every member of a cross-border group",
          "[forge][world-tools][handoff]") {
    const Fixture fixture;
    Json beforeRestart;
    {
        Workspace workspace(fixture.options);
        const auto builder = openTown(workspace);
        const auto editor = workspace.localEditorSession();
        send(workspace,builder,{{"op","apply"},{"id","place"},{"commands",Json::array({
            {{"type","create_region"},{"id",West}}, {{"type","create_region"},{"id",East}},
            place(5182),place(5183),place(5184),select(5183,2)})}});
        reserve(workspace,builder,West);
        const auto grouped = send(workspace,builder,{{"op","apply"},{"id","group"},{"commands",Json::array({group(5183)})}});
        const auto both = Json::array({West,East});
        CHECK(grouped.at("affected_regions") == both);
        const auto& world = workspace.worldInspection("town").session();
        const auto ids = world.identities();
        const auto groups = world.groups();
        REQUIRE(groups.size() == 1);
        send(workspace,editor,{{"op","take_over"},{"id","claim"},{"region",West}});
        send(workspace,builder,{{"op","undo"},{"id","blocked-undo"}},false);
        send(workspace,builder,{{"op","apply"},{"id","ungroup-from-east"},{"commands",Json::array({
            select(5184,1),{{"type","ungroup"},{"selection","gate"}}})}},false);
        send(workspace,builder,{{"op","apply"},{"id","replace-same-spawn"},{"commands",Json::array({
            select(5182,1),{{"type","remove"},{"selection","gate"}},place(5182)})}},false);
        CHECK(workspace.worldInspection("town").session().identities() == ids);
        CHECK(workspace.worldInspection("town").session().groups() == groups);

        send(workspace,editor,{{"op","take_over"},{"id","return"},{"region",West},{"assignee","builder"}});
        CHECK(send(workspace,builder,{{"op","undo"},{"id","undo"}}).at("affected_regions") == both);
        send(workspace,editor,{{"op","take_over"},{"id","reclaim"},{"region",West}});
        send(workspace,builder,{{"op","redo"},{"id","blocked-redo"}},false);
        CHECK(workspace.worldInspection("town").session().groups().empty());
        beforeRestart = town(workspace);
    }
    Workspace recovered(fixture.options);
    CHECK(town(recovered) == beforeRestart);
    CHECK(recovered.worldInspection("town").session().groups().empty());
    CHECK(town(recovered).at("can_redo") == true);
}

TEST_CASE("A manual group edit transfers only its reserved region and replays that decision",
          "[forge][world-tools][handoff]") {
    const Fixture fixture;
    Json beforeRestart;
    {
        Workspace workspace(fixture.options);
        const auto builder = openTown(workspace);
        const auto editor = workspace.localEditorSession();
        send(workspace,builder,{{"op","apply"},{"id","place"},{"commands",Json::array({
            {{"type","create_region"},{"id",West}},place(5182),place(5183),select(5182,2)})}});
        reserve(workspace,builder,West);
        const auto changed = send(workspace,editor,{{"op","apply"},{"id","group"},{"commands",Json::array({group(5182)})}});
        CHECK(changed.at("handoff").at("region") == West);
        CHECK(changed.at("owner") == "builder");
        CHECK(changed.at("generation") == 1);
        beforeRestart = town(workspace);
    }
    Workspace recovered(fixture.options);
    CHECK(town(recovered) == beforeRestart);
    CHECK(recovered.worldInspection("town").session().groups().size() == 1);
}

TEST_CASE("Old native-only reservation decisions replay without exempting future edits",
          "[forge][world-tools][handoff]") {
    const Fixture fixture;
    std::string builder;
    {
        Workspace workspace(fixture.options);
        builder = openTown(workspace);
        const auto editor = workspace.localEditorSession();
        send(workspace,builder,{{"op","apply"},{"id","place"},{"commands",Json::array({
            {{"type","create_region"},{"id",West}},place(5182),place(5183),select(5182,2)})}});
        reserve(workspace,builder,West);
        send(workspace,editor,{{"op","take_over"},{"id","claim"},{"region",West}});
        REQUIRE(town(workspace).at("revision") == 4);
    }
    // Older hosts accepted this group because it didn't change native bytes.
    const Json request{{"op","apply"},{"draft","town"},{"id","legacy-group"},{"generation",1u},
                       {"revision",4u},{"commands",Json::array({group(5182)})}};
    const Json saved{{"ok",true},{"revision",5u},{"generation",1u},{"owner","builder"}};
    const Json entry{{"version",2u},{"action","change"},{"agent","builder"},{"request",request},{"result",saved}};
    REQUIRE(std::ofstream(fixture.state.path() / "journal.jsonl", std::ios::app) << entry.dump() << '\n');
    Workspace recovered(fixture.options);
    CHECK(town(recovered).at("revision") == 5);
    CHECK(recovered.worldInspection("town").session().groups().size() == 1);
    send(recovered,builder,{{"op","undo"},{"id","blocked-undo"}},false);
}

TEST_CASE("Region asset actions respect reservations after handoff and preserve a pending redo",
          "[forge][world-tools][handoff]") {
    const Fixture fixture;
    Workspace workspace(fixture.options);
    const auto builder = openTown(workspace);
    const auto editor = workspace.localEditorSession();
    const Json destination{{"family","region"},{"id",East}};
    send(workspace,builder,{{"op","asset"},{"id","new-west"},{"action","new"},
                            {"arguments",{{"family","region"},{"id",West}}}});
    auto copy = destination;
    copy["source"] = West;
    send(workspace,builder,{{"op","asset"},{"id","copy-east"},{"action","copy"},{"arguments",copy}});
    send(workspace,builder,{{"op","undo"},{"id","undo-copy"}});
    reserve(workspace,builder,East);
    send(workspace,editor,{{"op","take_over"},{"id","claim"},{"region",East}});
    const auto encoded = workspace.worldInspection("town").session().exportRegion(West);
    auto imported = destination;
    imported["terrain"] = StagedInput{"terrain",encoded.terrain}.describe();
    imported["locations"] = StagedInput{"locations",encoded.locations}.describe();
    send(workspace,builder,{{"op","asset"},{"id","new"},{"action","new"},{"arguments",destination}},false);
    send(workspace,builder,{{"op","asset"},{"id","copy"},{"action","copy"},{"arguments",copy}},false);
    send(workspace,builder,{{"op","asset"},{"id","import"},{"action","import"},{"arguments",imported}},false);
    send(workspace,builder,{{"op","redo"},{"id","redo-denied"}},false);
    REQUIRE(town(workspace).at("can_redo") == true);
    CHECK_FALSE(workspace.worldInspection("town").session().terrainSnapshot(East));
    send(workspace,editor,{{"op","take_over"},{"id","return"},{"region",East},{"assignee","builder"}});
    send(workspace,builder,{{"op","asset"},{"id","stale"},{"action","new"},{"generation",1u},
                            {"arguments",destination}},false);
    send(workspace,builder,{{"op","redo"},{"id","redo"}});
    CHECK(workspace.worldInspection("town").session().terrainSnapshot(East));
}
