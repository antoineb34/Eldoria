#include <cstdint>
#include <fstream>
#include <string>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include "../support/CacheFixture.h"
#include "archive/ArchiveHashes.h"
#include "archive/ArchiveWriter.h"
#include "definition/DefinitionSession.h"
#include "definition/npc/NpcStore.h"
#include "live/LiveWorkspace.h"
#include "publication/CacheFingerprint.h"

namespace {
using namespace eld;
using namespace eld::forge;
using live::Workspace;
using Json = nlohmann::json;

struct Fixture {
    test::CacheFixture source;
    test::TemporaryDirectory state{"eldoria-handoff"};
    LiveServiceOptions options{source.root(),state.path(),state.path() / "live.sock","builder",{}};

    Fixture() {
        using archive::hashName;
        auto configs = source.cache().open(cache::IndexId::Config);
        constexpr auto raw = binary::CompressionType::None;
        REQUIRE(configs.create({{0},raw}) == 0);
        REQUIRE(configs.create({{0},raw}) == 1);
        const archive::ArchiveWriter definitions{{{hashName("npc.dat"),{0,1,0}}, {hashName("npc.idx"),{0,1,0,1}}}};
        REQUIRE(configs.create({definitions.serialize(),raw}) == 2);
    }

    std::size_t journalEntries() const {
        std::ifstream stream(state.path() / "journal.jsonl");
        REQUIRE(stream);
        std::size_t count = 0;
        for (std::string line; std::getline(stream,line);) ++count;
        return count;
    }
};

std::string join(Workspace& workspace, const std::string& name) {
    return workspace.run({{"op","join"},{"agent",name}}).at("session").get<std::string>();
}

Json send(Workspace& workspace, const std::string& session, Json request, bool accepted = true) {
    request["session"] = session;
    const auto reply = workspace.run(request);
    INFO(request.at("op").dump() << " returned " << reply.dump());
    REQUIRE(reply.at("ok") == accepted);
    return reply;
}

Json draft(const Workspace& workspace) {
    return workspace.status().at("drafts").at("guard");
}

Json renameGuard(std::string id, unsigned revision, std::string name) {
    const Json command{{"type","definition.set"},{"fields",{{"name",name}}}};
    return {{"op","apply"},{"draft","guard"},{"id",id},{"revision",revision},{"commands",Json::array({command})}};
}

void startGuard(Workspace& workspace, const std::string& owner, bool shared) {
    const Json target{{"type","definition"},{"family","npc"},{"id",0u}};
    send(workspace,owner,{{"op","open"},{"id","open"},{"draft","guard"},{"shared",shared},
                          {"document",true},{"target",target}});
    send(workspace,owner,renameGuard("initial",0,"Scout"));
    CHECK(draft(workspace).at("generation") == 0);
}

void checkNotice(const Workspace& workspace, const std::string& previous, const std::string& next, unsigned generation) {
    const auto agents = workspace.status().at("agents");
    for (const auto& agent : agents) {
        if (agent.at("agent") != previous) continue;
        const auto& notice = agent.at("last_handoff");
        REQUIRE(notice.is_object());
        CHECK(notice.at("draft") == "guard");
        CHECK(notice.at("new_owner") == next);
        CHECK(notice.at("generation") == generation);
        CHECK(agent.at("active_draft").is_null());
        return;
    }
    FAIL("Displaced participant missing from status");
}
}

TEST_CASE("The first manual edit transfers a private draft only after the edit succeeds", "[forge][handoff]") {
    const Fixture fixture;
    const auto original = cacheFingerprint(fixture.source.root());
    std::string builder, editor, human;
    {
        Workspace workspace(fixture.options);
        builder = join(workspace,"builder");
        startGuard(workspace,builder,false);
        const auto before = draft(workspace);
        editor = workspace.localEditorSession();
        human = workspace.status().at("local_editor").get<std::string>();
        CHECK_FALSE(human.empty());
        CHECK(human != "builder");
        CHECK(editor != builder);
        CHECK(workspace.localEditorSession() == editor);
        CHECK(workspace.status().at("agents").size() == 2);

        // Opening an inspector, a stale edit and an invalid command all leave the writer in place.
        send(workspace,editor,{{"op","inspect"},{"draft","guard"},{"query","summary"}});
        CHECK(send(workspace,editor,renameGuard("stale",0,"Rejected"),false).at("category") == "conflict");
        auto invalid = renameGuard("invalid",1,"Rejected");
        invalid["commands"][0]["fields"]["unknown_field"] = 1;
        send(workspace,editor,invalid,false);
        CHECK(draft(workspace) == before);
        CHECK(npc::NpcStore(*workspace.projectView().cache).read(0)->name == "Scout");

        const auto lines = fixture.journalEntries();
        auto value = workspace.definitionInspection("guard").draft();
        std::get<npc::NpcDefinition>(value).name = "Watchman";
        const DefinitionTarget npcTarget{DefinitionFamily::Npc,0,{}};
        const CommandSequence edit{npcTarget,{DefinitionCommand{value,std::nullopt}}};
        const auto changed = workspace.applyDefinition(editor,"guard",1,"replace-name",edit);
        INFO(changed.dump());
        REQUIRE(changed.at("ok") == true);
        CHECK(fixture.journalEntries() == lines + 1);
        const auto after = draft(workspace);
        CHECK(after.at("owner") == human);
        CHECK(after.at("revision") == 2);
        CHECK(after.at("generation") == 1);
        CHECK(after.at("document_id") == before.at("document_id"));
        CHECK(after.at("transaction_authors") == Json::array({"builder",human}));
        CHECK(npc::NpcStore(*workspace.projectView().cache).read(0)->name == "Watchman");
        checkNotice(workspace,"builder",human,1);
        CHECK(workspace.applyDefinition(editor,"guard",1,"replace-name",edit) == changed);
        CHECK(fixture.journalEntries() == lines + 1);
    }

    Workspace resumed(fixture.options);
    CHECK(resumed.localEditorSession() == editor);
    checkNotice(resumed,"builder",human,1);
    auto late = renameGuard("late",2,"Rejected");
    late["generation"] = 1u;
    CHECK(send(resumed,builder,late,false).at("category") == "conflict");
    send(resumed,editor,{{"op","undo"},{"draft","guard"},{"revision",2u},{"id","restore-agent-edit"}});
    CHECK(draft(resumed).at("owner") == human);
    CHECK(draft(resumed).at("generation") == 1);
    CHECK(npc::NpcStore(*resumed.projectView().cache).read(0)->name == "Scout");
    CHECK(cacheFingerprint(fixture.source.root()) == original);
}

TEST_CASE("Handoff fences queued writes while preserving explicit shared collaboration", "[forge][handoff]") {
    const Fixture fixture;
    std::string writer, peer, editor, human;
    Json receipt;
    const Json handoff{{"op","take_over"},{"draft","guard"},{"id","take"},{"revision",1u},{"generation",0u}};
    const Json waitingDelivery{{"op","deliver"},{"draft","guard"},{"id","waiting"},{"revision",1u},{"generation",0u}};
    const Json member{{"draft","guard"},{"revision",1u},{"generation",0u}};
    const Json waitingSet{{"op","commit_set"},{"id","waiting-set"},{"commit_revision",0u},{"members",Json::array({member})}};
    {
        Workspace workspace(fixture.options);
        writer = join(workspace,"writer");
        peer = join(workspace,"peer");
        editor = workspace.localEditorSession();
        human = workspace.status().at("local_editor").get<std::string>();
        send(workspace,writer,{{"op","open"},{"draft","other"},{"id","other-open"},
            {"target",{{"type","new_definition"},{"family","npc"}}}});
        startGuard(workspace,writer,true);
        const auto original = draft(workspace);
        CHECK(send(workspace,peer,handoff,false).at("category") == "conflict");
        auto stale = handoff;
        stale["revision"] = 0u;
        CHECK(send(workspace,editor,stale,false).at("category") == "conflict");
        stale["revision"] = 1u;
        stale["generation"] = 1u;
        CHECK(send(workspace,editor,stale,false).at("category") == "conflict");
        CHECK(draft(workspace) == original);

        receipt = send(workspace,editor,handoff);
        CHECK(send(workspace,editor,handoff) == receipt);
        const auto state = draft(workspace);
        CHECK(state.at("revision") == 2);
        CHECK(state.at("generation") == 1);
        CHECK(state.at("shared") == true);
        CHECK(state.at("owner") == human);
        CHECK(state.at("history_cursor") == original.at("history_cursor"));
        CHECK(state.at("transaction_authors") == original.at("transaction_authors"));
        checkNotice(workspace,"writer",human,1);

        // Execute requests captured while the original writer still had authority.
        CHECK(send(workspace,writer,waitingDelivery,false).at("category") == "conflict");
        CHECK(send(workspace,writer,waitingSet,false).at("category") == "conflict");
        CHECK(workspace.status().at("commit_revision") == 0);
        CHECK(draft(workspace) == state);
        send(workspace,writer,{{"op","leave"}});
    }
    Workspace recovered(fixture.options);
    CHECK(send(recovered,editor,handoff) == receipt);
    checkNotice(recovered,"writer",human,1);
    CHECK(send(recovered,writer,waitingDelivery,false).at("category") == "conflict");
    auto postTransfer = renameGuard("revoked",2,"Rejected");
    postTransfer["generation"] = 1u;
    CHECK(send(recovered,writer,postTransfer,false).at("category") == "conflict");
    CHECK(send(recovered,peer,renameGuard("missing",2,"Rejected"),false).at("category") == "conflict");
    auto edit = renameGuard("peer-edit",2,"Watchman");
    edit["generation"] = 1u;
    send(recovered,peer,edit);
    CHECK(draft(recovered).at("owner") == human);
    auto independent = renameGuard("independent",0,"Assistant");
    independent["draft"] = "other";
    send(recovered,writer,independent);
    CHECK(recovered.status().at("drafts").at("other").at("generation") == 0);

    send(recovered,editor,{{"op","take_over"},{"assignee","writer"},{"draft","guard"},
                           {"id","return"},{"revision",3u},{"generation",1u}});
    CHECK(draft(recovered).at("owner") == "writer");
    CHECK(draft(recovered).at("generation") == 2);
    auto current = waitingSet;
    current["members"][0]["revision"] = 4u;
    current["id"] = "wrong-generation";
    CHECK(send(recovered,writer,current,false).at("category") == "conflict");
    current["members"][0]["generation"] = 2u;
    current["id"] = "current";
    send(recovered,writer,current);
    CHECK(recovered.status().at("commit_revision") == 1);
    CHECK(npc::NpcStore(recovered.projectCache()).read(0)->name == "Watchman");
}

TEST_CASE("Handing off a background draft preserves unrelated participant focus", "[forge][handoff]") {
    const Fixture fixture;
    Workspace workspace(fixture.options);
    const auto artist = join(workspace,"artist");
    const auto writer = join(workspace,"writer");
    startGuard(workspace,writer,false);
    for (const auto& [session,name] : {std::pair{artist,"portrait"},std::pair{writer,"banner"}}) {
        send(workspace,session,{{"op","open"},{"id","background"},{"draft",name},
            {"target",{{"type","new_definition"},{"family","npc"}}}});
    }
    send(workspace,writer,{{"op","take_over"},{"draft","guard"},{"id","pass"},
        {"assignee","artist"},{"revision",1u},{"generation",0u}});
    const auto agents = workspace.status().at("agents");
    REQUIRE(agents.size() == 2);
    for (const auto& agent : agents)
        CHECK(agent.at("active_draft") == (agent.at("agent") == "writer" ? "banner" : "portrait"));
    CHECK(draft(workspace).at("owner") == "artist");
}
