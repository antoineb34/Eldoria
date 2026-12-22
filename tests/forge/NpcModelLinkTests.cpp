#include <fstream>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <nlohmann/json.hpp>

#include "../support/CacheFixture.h"
#include "archive/ArchiveHashes.h"
#include "archive/ArchiveWriter.h"
#include "assets/model/ModelEncoder.h"
#include "assets/model/ModelStore.h"
#include "definition/npc/NpcStore.h"
#include "editor/NpcComponentEditor.h"
#include "graphics/appearance/NpcAppearanceBuilder.h"
#include "live/LiveWorkspace.h"
#include "model/ModelSession.h"
#include "publication/CacheFingerprint.h"

namespace {
using namespace eld;
using namespace eld::forge;
using Json = nlohmann::json;
using Bytes = std::vector<std::uint8_t>;
using Ids = std::vector<std::uint16_t>;
namespace native = assets::model;

constexpr std::uint16_t Original = 5432;
constexpr std::uint16_t White = 127;

// Both NPCs use model 0. NPC 0 also repeats that ID in a second body slot
// and in its dialogue model list.
struct Npcs {
    test::CacheFixture source;

    Npcs() {
        REQUIRE(std::ofstream(source.root() / ".asset-pipeline-copy"));
        const auto cache = source.cache();
        auto config = cache.open(cache::IndexId::Config);
        using archive::hashName;
        constexpr auto raw = binary::CompressionType::None;
        REQUIRE(config.create({{0},raw}) == 0);
        REQUIRE(config.create({{0},raw}) == 1);
        const archive::ArchiveWriter definitions{{
            {hashName("npc.dat"),{0,2, 1,2,0,0,0,0,60,1,0,0,0, 1,1,0,0,0}},
            {hashName("npc.idx"),{0,2,0,11,0,5}}
        }};
        REQUIRE(config.create({definitions.serialize(),raw}) == 2);
        REQUIRE(config.create({{0},raw}) == 3);
        REQUIRE(config.create({{0},raw}) == 4);
        const archive::ArchiveWriter metadata{{{hashName("model_version"),{}},{hashName("model_crc"),{}},
                                               {hashName("model_index"),{}}}};
        REQUIRE(config.create({metadata.serialize(),raw}) == 5);
        REQUIRE(config.create({archive::ArchiveWriter{}.serialize(),raw}) == 6);
        native::Model triangle;
        triangle.vertices = {{-8,0,0},{8,0,0},{0,-8,0}};
        triangle.faces = {{.a=0,.b=1,.c=2,.color=Original}};
        REQUIRE(native::ModelStore(cache).create(triangle) == 0);
    }
};

Json paint() {
    return Json::array({
        {{"type","select_geometry"},{"save_as","part"},{"mesh","Cache mesh"},
            {"element","face"},{"query",{{"type","all"}}}},
        {{"type","recolor"},{"selection","part"},{"color",{1,1,1}}}
    });
}

Json send(live::Workspace& workspace, const Json& request, bool success = true) {
    const auto result = workspace.run(request);
    INFO(request.at("id").dump() << " returned " << result.dump());
    REQUIRE(result.at("ok") == success);
    return result;
}

Ids colors(const live::ProjectView& view, unsigned id, bool head = false) {
    const auto npc = npc::NpcStore(*view.cache).read(id);
    const auto found = view.npcOverrides.find(id);
    const graphics::NpcModelOverrides empty;
    const auto assembled = graphics::NpcAppearanceBuilder{}.build(*npc,native::ModelStore(*view.cache),head,
        found == view.npcOverrides.end() ? empty : found->second);
    REQUIRE(assembled);
    Ids result;
    for (const auto& face : assembled->faces) result.push_back(face.color);
    return result;
}

void checkPrivateView(const live::ProjectView& view, bool edited) {
    REQUIRE(view.diagnostics.empty());
    CHECK(native::ModelStore(*view.cache).count() == 1);
    CHECK(npc::NpcStore(*view.cache).read(0)->modelIds == Ids{0,0});
    CHECK(colors(view,0) == Ids{Original,edited ? White : Original});
    CHECK(colors(view,0,true) == Ids{Original});
    CHECK(colors(view,1) == Ids{Original});
    if (edited) {
        REQUIRE(view.npcOverrides.size() == 1);
        const auto& links = view.npcOverrides.at(0);
        REQUIRE(links.size() == 1);
        CHECK(links.at({false,1}).draft == "shape");
    } else {
        CHECK(view.npcOverrides.empty());
    }
}

struct Outcome {
    Bytes draft, definitions, original, copy;
    bool operator==(const Outcome&) const = default;
};

Outcome editOneSlot(const Npcs& fixture, bool local) {
    test::TemporaryDirectory state{"eldoria-npc-copy"};
    const LiveServiceOptions options{fixture.source.root(),state.path(),state.path()/"forge.sock","builder",{}};
    Outcome result;
    std::string session;
    {
        live::Workspace workspace(options);
        session = local ? workspace.localEditorSession() :
            workspace.run({{"op","join"},{"agent","builder"}}).at("session").get<std::string>();
        const auto revision = workspace.projectRevision();
        const elforge::NpcComponentEditor editor{0,1,0,false,revision};
        auto request = editor.request(session,"shape");
        auto invalid = request;
        invalid["id"] = "bad-initial-edit";
        auto bad = paint();
        bad.back()["selection"] = "missing";
        invalid["arguments"]["commands"] = bad;
        send(workspace,invalid,false);
        CHECK(workspace.status().at("drafts").empty());
        CHECK(workspace.projectRevision() == revision);
        checkPrivateView(workspace.projectView(),false);

        if (local) {
            const auto opened = send(workspace,request);
            REQUIRE(opened.at("revision") == 0);
            checkPrivateView(workspace.projectView(),false);
            const Json apply{{"op","apply"},{"draft","shape"},{"session",session},{"revision",0u},
                             {"id","paint"},{"commands",paint()}};
            auto rejected = apply;
            rejected["id"] = "bad-edit";
            rejected["commands"] = bad;
            send(workspace,rejected,false);
            CHECK(workspace.modelRevision("shape")->revision == 0);
            checkPrivateView(workspace.projectView(),false);
            send(workspace,apply);
        } else {
            // Independent protocol request, including the first edit in the same transaction.
            request = {{"op","npc_model"},{"draft","shape"},{"session",session},{"id","agent-paint"},
                {"arguments",{{"id",0u},{"part","body"},{"slot",1u},{"model",0u},
                              {"project_revision",revision},{"scope","private"},{"commands",paint()}}}};
            const auto receipt = send(workspace,request);
            CHECK(send(workspace,request) == receipt);
        }
        const auto active = workspace.projectView();
        checkPrivateView(active,true);
        CHECK(native::ModelStore(workspace.projectCache()).count() == 1);
        result.draft = native::ModelEncoder{}.encode(workspace.modelInspection("shape").compileWithReport().model);

        auto stale = editor.request(session,"different");
        CHECK(send(workspace,stale,false).at("category") == "conflict");
        send(workspace,{{"op","undo"},{"draft","shape"},{"revision",1u},{"session",session},{"id","undo"}});
        checkPrivateView(workspace.projectView(),false);
        checkPrivateView(active,true);
        send(workspace,{{"op","redo"},{"draft","shape"},{"revision",2u},{"session",session},{"id","redo"}});
        checkPrivateView(workspace.projectView(),true);
    }
    {
        live::Workspace recovered(options);
        checkPrivateView(recovered.projectView(),true);
        send(recovered,{{"op","deliver"},{"draft","shape"},{"revision",3u},{"session",session},{"id","commit"}});
        CHECK(recovered.status().at("commit_revision") == 1);
        CHECK(recovered.projectView().npcOverrides.empty());
        const auto committed = recovered.projectCache();
        result.definitions = committed.open(cache::IndexId::Config).get(2).decodedBytes();
        result.original = committed.open(cache::IndexId::Models).get(0).decodedBytes();
        result.copy = committed.open(cache::IndexId::Models).get(1).decodedBytes();
        CHECK(result.copy == result.draft);
        CHECK(result.original == fixture.source.cache().open(cache::IndexId::Models).get(0).decodedBytes());
    }
    live::Workspace reopened(options);
    const auto cache = reopened.projectCache();
    CHECK(native::ModelStore(cache).count() == 2);
    const npc::NpcStore npcs(cache);
    CHECK(npcs.read(0)->modelIds == Ids{0,1});
    CHECK(npcs.read(0)->headModelIds == Ids{0});
    CHECK(npcs.read(1)->modelIds == Ids{0});
    CHECK(cache.open(cache::IndexId::Config).get(2).decodedBytes() == result.definitions);
    CHECK(cache.open(cache::IndexId::Models).get(1).decodedBytes() == result.copy);
    CHECK(colors(reopened.projectView(),0) == Ids{Original,White});
    CHECK(colors(reopened.projectView(),1) == Ids{Original});
    send(reopened,{{"op","compensate"},{"session",session},{"commit_revision",1u},{"id","compensate"}});
    checkPrivateView(reopened.projectView(),false);
    return result;
}

TEST_CASE("ElForge and a joined author produce identical isolated NPC component edits",
          "[forge][npc-component][project-view]") {
    const Npcs fixture;
    const auto fingerprint = cacheFingerprint(fixture.source.root());
    const auto editor = editOneSlot(fixture,true);
    const auto agent = editOneSlot(fixture,false);
    CHECK(editor == agent);
    CHECK(cacheFingerprint(fixture.source.root()) == fingerprint);
}

TEST_CASE("NPC dialogue edits stay separate and explicit shared changes reach every occurrence",
          "[forge][npc-component][project-view]") {
    const Npcs fixture;
    test::TemporaryDirectory state{"eldoria-npc-scope"};
    live::Workspace workspace({fixture.source.root(),state.path(),state.path()/"forge.sock","builder",{}});
    const auto session = workspace.localEditorSession();
    const bool shared = GENERATE(false,true);
    const elforge::NpcComponentEditor selection{0,0,0,true,workspace.projectRevision(),shared};
    auto request = selection.request(session,"shape");
    request["arguments"]["commands"] = paint();
    send(workspace,request);
    const auto active = workspace.projectView();
    CHECK(colors(active,0,true) == Ids{White});
    CHECK(colors(active,0) == (shared ? Ids{White,White} : Ids{Original,Original}));
    CHECK(colors(active,1) == Ids{shared ? White : Original});
    send(workspace,{{"op","deliver"},{"draft","shape"},{"revision",1u},{"session",session},{"id","commit"}});
    const auto committed = workspace.projectCache();
    CHECK(native::ModelStore(committed).count() == (shared ? 1 : 2));
    const auto first = npc::NpcStore(committed).read(0);
    CHECK(first->modelIds == Ids{0,0});
    CHECK(first->headModelIds.front() == (shared ? 0 : 1));
    CHECK(colors(workspace.projectView(),0,true) == Ids{White});
}
}


TEST_CASE("Multiple linked NPC copies commit with pending definition edits", "[forge][npc-component][project-view]") {
    const Npcs fixture;
    test::TemporaryDirectory state{"eldoria-npc-group"};
    LiveServiceOptions options{fixture.source.root(),state.path(),state.path()/"forge.sock","builder",{}};
    std::string session;
    {
        live::Workspace workspace(options);
        session = workspace.localEditorSession();
        send(workspace,{{"op","open"},{"draft","actor"},{"session",session},{"id","open-npc"},
                        {"document",true},{"target",{{"type","definition"},{"family","npc"},{"id",0u}}}});
        send(workspace,{{"op","apply"},{"draft","actor"},{"session",session},{"id","name-npc"},{"revision",0u},
                        {"commands",Json::array({{{"type","definition.set"},{"fields",{{"name","Scout"}}}}})}});
        for (const auto head : {false,true}) {
            const elforge::NpcComponentEditor selection{0,static_cast<std::uint16_t>(head?0:1),0,head,workspace.projectRevision(),false};
            auto request = selection.request(session,head?"head":"body");
            request["arguments"]["commands"] = paint();
            send(workspace,request);
        }
        auto before = workspace.status();
        CHECK(send(workspace,{{"op","deliver"},{"draft","body"},{"session",session},{"id","solo"},{"revision",1u}},false).at("category") == "conflict");
        CHECK(send(workspace,{{"op","apply"},{"draft","actor"},{"session",session},{"id","touch-npc"},{"revision",1u},
                        {"commands",Json::array({{{"type","definition.set"},{"fields",{{"modelIds",{0u}}}}}})}},false).at("category") == "conflict");
        CHECK(workspace.status().at("drafts") == before.at("drafts"));
        CHECK(colors(workspace.projectView(),0,true) == Ids{White});
        CHECK(colors(workspace.projectView(),0) == Ids{Original,White});
        const auto request = Json{{"op","commit_set"},{"session",session},{"id","group"},{"commit_revision",0u},
            {"members",Json::array({{{"draft","actor"},{"revision",1u}},{{"draft","head"},{"revision",1u}},{{"draft","body"},{"revision",1u}}})}};
        const auto result = send(workspace,request);
        CHECK(result.at("commit_revision")==1);
        CHECK(send(workspace,request)==result);
    }
    live::Workspace reopened(options);
    const auto cache = reopened.projectCache();
    CHECK(native::ModelStore(cache).count() == 3);
    const auto first = npc::NpcStore(cache).read(0);
    CHECK(first->name == "Scout");
    CHECK(first->modelIds == Ids{0,2});
    CHECK(first->headModelIds == Ids{1});
    CHECK(colors(reopened.projectView(),0,true) == Ids{White});
    CHECK(colors(reopened.projectView(),0) == Ids{Original,White});
    CHECK(colors(reopened.projectView(),1) == Ids{Original});
    send(reopened,{{"op","compensate"},{"session",session},{"commit_revision",1u},{"id","compensate"}});
    checkPrivateView(reopened.projectView(),false);
}

TEST_CASE("Changing a repeated list cannot silently move an active private edit", "[forge][npc-component]") {
    const Npcs fixture;
    test::TemporaryDirectory state{"eldoria-npc-slots"};
    live::Workspace workspace({fixture.source.root(),state.path(),state.path()/"forge.sock","builder",{}});
    const auto session = workspace.localEditorSession();
    send(workspace,{{"op","open"},{"draft","actor"},{"session",session},{"id","open-npc"},
        {"document",true},{"target",{{"type","definition"},{"family","npc"},{"id",0u}}}});
    const elforge::NpcComponentEditor selection{0,0,0,false,workspace.projectRevision()};
    auto request = selection.request(session,"first");
    request["arguments"]["commands"] = paint();
    send(workspace,request);
    const Json shorten{{"op","apply"},{"draft","actor"},{"session",session},{"id","shorten"},{"revision",0u},
        {"commands",Json::array({{{"type","definition.set"},{"fields",{{"modelIds",{0u}}}}}})}};
    const auto before = workspace.projectRevision();
    CHECK(send(workspace,shorten,false).at("category") == "conflict");
    CHECK(workspace.projectRevision() == before);
    CHECK(colors(workspace.projectView(),0) == Ids{White,Original});
    send(workspace,{{"op","undo"},{"draft","first"},{"revision",1u},{"session",session},{"id","unlink"}});
    send(workspace,shorten);
    CHECK(colors(workspace.projectView(),0) == Ids{Original});
}

TEST_CASE("Undone component edits cannot restore an obsolete shared model", "[forge][npc-component]") {
    const Npcs fixture;
    test::TemporaryDirectory state{"eldoria-npc-stale-copy"};
    live::Workspace workspace({fixture.source.root(),state.path(),state.path()/"forge.sock","builder",{}});
    const auto session = workspace.localEditorSession();
    const elforge::NpcComponentEditor first{0,0,0,false,workspace.projectRevision()};
    auto request = first.request(session,"before");
    request["arguments"]["commands"] = paint();
    send(workspace,request);
    send(workspace,{{"op","save_document"},{"draft","before"},{"revision",1u},{"session",session},{"id","checkpoint"}});
    send(workspace,{{"op","undo"},{"draft","before"},{"revision",2u},{"session",session},{"id","unlink"}});
    const elforge::NpcComponentEditor shared{1,0,0,false,workspace.projectRevision(),true};
    request = shared.request(session,"common");
    request["arguments"]["commands"] = paint();
    send(workspace,request);

    const elforge::NpcComponentEditor refreshed{0,0,0,false,workspace.projectRevision()};
    const auto current = send(workspace,refreshed.request(session,"fresh"));
    REQUIRE(current.at("draft") == "fresh");
    CHECK(workspace.modelInspection("fresh").compileWithReport().model.faces.at(0).color == White);
    for (const auto op : {"redo","discard_document","apply"}) {
        Json late{{"op",op},{"draft","before"},{"id",std::string("late-")+op},{"session",session},{"revision",3u}};
        if (late.at("op") == "apply") late["commands"] = paint();
        CHECK(send(workspace,late,false).at("category") == "conflict");
        CHECK(workspace.projectView().npcOverrides.empty());
    }
    send(workspace,{{"op","apply"},{"draft","fresh"},{"revision",0u},{"session",session},{"id","activate"},{"commands",paint()}});
    send(workspace,{{"op","undo"},{"draft","common"},{"revision",1u},{"session",session},{"id","undo-shared"}});
    CHECK(send(workspace,{{"op","redo"},{"draft","before"},{"revision",3u},{"session",session},{"id","duplicate"}},false).at("category") == "conflict");
    elforge::NpcComponentEditor again{0,0,0,false,workspace.projectRevision()};
    CHECK(send(workspace,again.request(session,"reopen")).at("draft") == "fresh");
    again.shared = true;
    CHECK(send(workspace,again.request(session,"shared-here"),false).at("category") == "conflict");
    CHECK(colors(workspace.projectView(),0) == Ids{White,Original});
}
