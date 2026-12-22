#include <cstdint>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <string>
#include <sys/file.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <nlohmann/json.hpp>

#include "../support/CacheFixture.h"
#include "archive/ArchiveHashes.h"
#include "archive/ArchiveWriter.h"
#include "assets/model/ModelStore.h"
#include "definition/npc/NpcStore.h"
#include "live/LiveSocket.h"
#include "live/LiveWorkspace.h"
#include "session/Validation.h"
#include "publication/CacheFingerprint.h"

namespace {
using namespace eld;
using namespace eld::forge;
using live::Workspace;
using Json = nlohmann::json;
namespace fs = std::filesystem;

struct ProjectFixture {
    test::CacheFixture source;
    test::TemporaryDirectory state{"eldoria-live-commits"};
    test::TemporaryDirectory project{"eldoria-project-commits"};
    const LiveServiceOptions options{source.root(), state.path(), state.path() / "forge.sock", "editor", project.path()};
    const fs::path journal = state.path() / "journal.jsonl";
    const fs::path manifest = project.path() / ".forge-release.json";

    ProjectFixture() {
        using archive::hashName;
        auto config = source.cache().open(cache::IndexId::Config);
        constexpr auto raw = binary::CompressionType::None;
        REQUIRE(config.create({{0}, raw}) == 0);
        REQUIRE(config.create({{0}, raw}) == 1);
        const archive::ArchiveWriter definitions{{{hashName("npc.dat"), {0, 1, 0}},
                                                   {hashName("npc.idx"), {0, 1, 0, 1}}}};
        REQUIRE(config.create({definitions.serialize(), raw}) == 2);
        REQUIRE(config.create({{0}, raw}) == 3);
        REQUIRE(config.create({{0}, raw}) == 4);
        const archive::ArchiveWriter metadata{{{hashName("model_version"), {}}, {hashName("model_crc"), {}},
                                               {hashName("model_index"), {}}}};
        REQUIRE(config.create({metadata.serialize(), raw}) == 5);
        const archive::ArchiveWriter textures{{{hashName("index.dat"), {0, 1, 0, 1, 2, 255, 0, 0, 0, 0, 0, 1, 0, 1, 0}},
                                               {hashName("0.dat"), {0, 0, 1}}}};
        REQUIRE(config.create({textures.serialize(), raw}) == 6);
    }

    Json review() const {
        std::ifstream file(manifest);
        if (!file || file.peek() == std::ifstream::traits_type::eof()) return nullptr;
        return Json::parse(file);
    }
};

struct Client {
    Workspace& workspace;
    std::string session = workspace.localEditorSession();

    Json run(Json request, bool success = true) const {
        request["session"] = session;
        const auto response = workspace.run(request);
        INFO(request.at("op").dump() << " returned " << response.dump());
        REQUIRE(response.at("ok") == success);
        return response;
    }

    Json plan() const { return run({{"op", "export-plan"}}).at("plan"); }

    void open(const std::string& name, const Json& target, const Json& command) const {
        run({{"op", "open"}, {"id", "open-" + name}, {"draft", name}, {"target", target},
             {"document", true}, {"shared", true}});
        run({{"op", "apply"}, {"id", "apply-" + name}, {"draft", name},
             {"revision", 0u}, {"commands", Json::array({command})}});
    }

    void makePair() const {
        open("body", {{"type", "new_model"}},
             {{"type", "primitive"}, {"kind", "cube"}, {"name", "Head"}, {"size", {16, 16, 16}}});
        open("actor", {{"type", "new_definition"}, {"family", "npc"}},
             {{"type", "definition.set"}, {"fields", {{"name", "Scout"}}}});
    }
};

// Deliberately list the consumer before its dependency. Both native IDs
// are still unknown when the caller prepares the request.
Json linkedCommit(const std::string& id = "link") {
    const Json model{{"ref", "body"}, {"kind", "model"}};
    const Json command{{"type", "definition.set"}, {"fields", {{"modelIds", Json::array({model})}}}};
    const Json actor{{"draft", "actor"}, {"revision", 1u}, {"commands", Json::array({command})}};
    const Json body{{"draft", "body"}, {"revision", 1u}};
    return {{"op", "commit_set"}, {"id", id}, {"commit_revision", 0u}, {"members", Json::array({actor, body})}};
}

void checkPending(const Client& editor) {
    const auto status = editor.workspace.status();
    CHECK(status.at("commit_revision") == 0);
    CHECK(status.at("commits").empty());
    CHECK(status.at("active_documents") == 2);
    CHECK(editor.plan().at("steps").empty());
    CHECK(editor.workspace.publishedAssets().empty());
    CHECK(assets::model::ModelStore(editor.workspace.projectCache()).count() == 0);
    CHECK(npc::NpcStore(editor.workspace.projectCache()).count() == 1);
    for (const auto* name : {"body", "actor"}) {
        const auto& draft = status.at("drafts").at(name);
        CHECK(draft.at("revision") == 1);
        CHECK(draft.at("delivered") == false);
        CHECK(editor.run({{"op", "export"}, {"draft", name}}).at("recipe").at("commands").size() == 1);
    }
}

void checkLinked(const Client& editor) {
    const auto status = editor.workspace.status();
    CHECK(status.at("commit_revision") == 1);
    REQUIRE(status.at("commits").size() == 1);
    CHECK(status.at("active_documents") == 0);
    CHECK(status.at("drafts").at("actor").at("delivered") == true);
    CHECK(status.at("drafts").at("body").at("delivered") == true);
    const auto steps = editor.plan().at("steps");
    REQUIRE(steps.size() == 2);
    CHECK(steps.at(0).at("name") == "body");
    CHECK(steps.at(1).at("name") == "actor");
    CHECK(steps.at(0).at("commit") == 1);
    CHECK(steps.at(1).at("commit") == 1);
    const auto committed = editor.workspace.projectCache();
    const auto actor = npc::NpcStore(committed).read(1);
    CHECK(actor->name == "Scout");
    REQUIRE(actor->modelIds.size() == 1);
    CHECK(actor->modelIds.front() == 0);
    CHECK_FALSE(assets::model::ModelStore(committed).read(actor->modelIds.front())->faces.empty());
    const auto recipe = editor.run({{"op", "export"}, {"draft", "actor"}}).at("recipe");
    REQUIRE(recipe.at("commands").size() == 2);
    CHECK(recipe.at("commands").back().at("fields").at("modelIds").at(0) == 0);
}
}

TEST_CASE("A linked project commit validates the owner and every revision before sealing anything",
          "[forge][project-commit]") {
    const ProjectFixture fixture;
    const auto source = cacheFingerprint(fixture.source.root());
    Workspace workspace(fixture.options);
    const Client editor{workspace};
    editor.makePair();
    const auto joined = workspace.run({{"op", "join"}, {"agent", "peer"}});
    const Client peer{workspace, joined.at("session").get<std::string>()};
    CHECK(peer.run(linkedCommit("denied"), false).at("category") == "conflict");
    auto stale = linkedCommit("stale");
    stale["members"][1]["revision"] = 0u;
    CHECK(editor.run(stale, false).at("category") == "conflict");
    auto staleProject = linkedCommit("stale-project");
    staleProject["commit_revision"] = 1u;
    CHECK(editor.run(staleProject, false).at("category") == "conflict");
    auto duplicate = linkedCommit("duplicate");
    duplicate["members"].push_back(Json(duplicate["members"].back()));
    editor.run(duplicate, false);
    checkPending(editor);

    // The model can be staged. Only the second native write discovers
    // that the NPC also references a nonexistent second model.
    auto invalid = linkedCommit("missing-model");
    invalid["members"][0]["commands"][0]["fields"]["modelIds"].push_back(37u);
    const auto rejection = editor.run(invalid, false);
    CHECK(rejection.at("message").get<std::string>().find("37") != std::string::npos);
    checkPending(editor);
    editor.run(linkedCommit());
    checkLinked(editor);
    CHECK(cacheFingerprint(fixture.source.root()) == source);
}

TEST_CASE("A linked project commit recovers one durable receipt and one compensating change",
          "[forge][project-commit]") {
    const ProjectFixture fixture;
    const auto source = cacheFingerprint(fixture.source.root());
    const Json undo{{"op", "compensate"}, {"id", "undo-link"}, {"commit_revision", 1u}};
    Json receipt, compensation;
    {
        Workspace workspace(fixture.options);
        const Client editor{workspace};
        editor.makePair();
        receipt = editor.run(linkedCommit());
        CHECK(editor.run(linkedCommit()) == receipt);
        checkLinked(editor);
    }
    {
        Workspace workspace(fixture.options);
        const Client editor{workspace};
        CHECK(editor.run(linkedCommit()) == receipt);
        checkLinked(editor);
        const auto pinned = workspace.projectView();
        const auto playtest = workspace.committedProjectView();
        CHECK(playtest.revision == 1);
        REQUIRE(playtest.cache);
        const auto copiedFrom = playtest.cache->list().at(0).path.parent_path();
        CHECK(cacheFingerprint(copiedFrom) == workspace.status().at("committed_snapshot").get<std::string>());
        CHECK(editor.run({{"op", "compensate"}, {"id", "stale-undo"}, {"commit_revision", 0u}}, false)
                  .at("category") == "conflict");
        const auto joined = workspace.run({{"op", "join"}, {"agent", "peer"}});
        const Client peer{workspace, joined.at("session").get<std::string>()};
        CHECK(peer.run(undo, false).at("category") == "conflict");
        compensation = editor.run(undo);
        CHECK(npc::NpcStore(*pinned.cache).count() == 2);
        CHECK(npc::NpcStore(*playtest.cache).count() == 2);
        const auto nextPlaytest = workspace.committedProjectView();
        CHECK(nextPlaytest.revision == 2);
        CHECK(npc::NpcStore(*nextPlaytest.cache).count() == 1);
        CHECK(npc::NpcStore(workspace.projectCache()).count() == 1);
        CHECK(assets::model::ModelStore(workspace.projectCache()).count() == 0);
        CHECK(editor.plan().at("steps").empty());
    }
    Workspace workspace(fixture.options);
    const Client editor{workspace};
    CHECK(editor.run(undo) == compensation);
    CHECK(workspace.status().at("commit_revision") == 2);
    CHECK(workspace.status().at("commits").size() == 2);
    CHECK(workspace.status().at("compensation_target").is_null());
    const auto archived = editor.run({{"op","export"},{"draft","actor"}}).at("recipe");
    CHECK(archived.at("commands").back().at("fields").at("modelIds").at(0) == 0);
    CHECK(editor.plan().at("steps").empty());
    CHECK(cacheFingerprint(fixture.source.root()) == source);
}

TEST_CASE("A torn project commit record leaves both drafts pending and supports a clean retry",
          "[forge][project-commit]") {
    const ProjectFixture fixture;
    const auto source = cacheFingerprint(fixture.source.root());
    std::uintmax_t boundary;
    {
        Workspace workspace(fixture.options);
        const Client editor{workspace};
        editor.makePair();
        boundary = fs::file_size(fixture.journal);
        editor.run(linkedCommit());
    }
    const auto length = fs::file_size(fixture.journal);
    REQUIRE(length > boundary + 1);
    fs::resize_file(fixture.journal, boundary + (length - boundary) / 2);
    Workspace workspace(fixture.options);
    const Client editor{workspace};
    CHECK(fs::file_size(fixture.journal) == boundary);
    checkPending(editor);
    editor.run(linkedCommit());
    checkLinked(editor);
    CHECK(cacheFingerprint(fixture.source.root()) == source);
}

TEST_CASE("Release review pins only committed content and expires on the next commit",
          "[forge][project-commit]") {
    const ProjectFixture fixture;
    const auto source = cacheFingerprint(fixture.source.root());
    Workspace workspace(fixture.options);
    const Client editor{workspace};
    editor.makePair();
    const auto prepare = [&](const std::string& id, std::uint64_t revision, bool success) {
        return editor.run({{"op", "prepare_release"}, {"id", id}, {"commit_revision", revision}}, success);
    };
    prepare("empty", 0, false);
    CHECK(fixture.review().is_null());
    editor.run(linkedCommit());
    const auto first = editor.plan();
    editor.open("local", {{"type", "definition"}, {"family", "npc"}, {"id", 0u}},
                {{"type", "definition.set"}, {"fields", {{"name", "Pending"}}}});
    editor.run({{"op", "save_document"}, {"id", "save"}, {"draft", "local"}, {"revision", 1u}});
    CHECK(editor.plan() == first);
    prepare("stale", 0, false);
    editor.run({{"op","prepare_release"},{"id","select-destination"},{"commit_revision",1u},
                {"destination","somewhere"}},false);
    CHECK(fixture.review().is_null());
    const auto receipt = prepare("review", 1, true);
    const auto review = fixture.review();
    REQUIRE(review.at("format") == "eldoria.forge.release");
    CHECK(review.at("version") == 1);
    CHECK(review.at("plan") == first);
    CHECK(review.at("commit_revision") == 1);
    CHECK(review.at("source_snapshot") == source);
    CHECK(review.at("candidate_snapshot") == receipt.at("candidate_snapshot"));
    CHECK(review.at("candidate_snapshot") != source);
    CHECK(npc::NpcStore(*workspace.projectView().cache).read(0)->name == "Pending");
    CHECK(npc::NpcStore(workspace.projectCache()).read(0)->name != "Pending");
    CHECK_FALSE(fs::exists(fixture.project.path() / "main_file_cache.dat"));

    const Json deliver{{"op", "deliver"}, {"id", "deliver-local"}, {"draft", "local"}, {"revision", 2u}};
    {
        // A publisher holding the reviewed manifest stable during final
        // promotion must see either the old head or the new one.
        live::Descriptor reader(::open(fixture.manifest.c_str(), O_RDONLY | O_CLOEXEC));
        REQUIRE(reader.get() >= 0);
        REQUIRE(::flock(reader.get(), LOCK_SH | LOCK_NB) == 0);
        CHECK(editor.run(deliver, false).at("category") == "conflict");
        CHECK(fixture.review() == review);
        CHECK(workspace.status().at("commit_revision") == 1);
        CHECK(workspace.status().at("drafts").at("local").at("delivered") == false);
        CHECK(editor.plan() == first);
    }
    editor.run(deliver);
    CHECK(workspace.status().at("commit_revision") == 2);
    CHECK(fixture.review().is_null());
    prepare("expired", 1, false);
    CHECK(fixture.review().is_null());
    prepare("current", 2, true);
    CHECK(fixture.review().at("plan") == editor.plan());
    CHECK(fixture.review().at("candidate_snapshot") != review.at("candidate_snapshot"));
    CHECK(cacheFingerprint(fixture.source.root()) == source);
}

TEST_CASE("A version one saved definition remains recoverable pending work across a version two commit",
          "[forge][project-commit]") {
    const ProjectFixture fixture;
    const auto source = cacheFingerprint(fixture.source.root());
    {
        // Version one journal records have no per-entry version. Save used
        // to include the checkpoint in the implicit export plan.
        std::ofstream journal(fixture.journal);
        const auto write = [&](const Json& entry) { journal << entry.dump() << '\n'; };
        write({{"format", "eldoria.forge.live.journal"}, {"version", 1u}, {"source_snapshot", source},
               {"world_builder", "editor"}, {"project", fixture.project.path().string()}});
        write({{"action", "join"}, {"agent", "editor"}, {"token", "old-session"}});
        const auto change = [&](Json request, unsigned revision) {
            request["draft"] = "pending";
            write({{"action", "change"}, {"agent", "editor"}, {"request", request},
                   {"result", {{"ok", true}, {"revision", revision}}}});
        };
        change({{"op", "open"}, {"id", "open-old"}, {"document", true}, {"shared", true},
                {"target", {{"type", "definition"}, {"family", "npc"}, {"id", 0u}}}}, 0);
        const Json rename{{"type", "definition.set"}, {"fields", {{"name", "Archer"}}}};
        change({{"op", "apply"}, {"id", "rename-old"}, {"revision", 0u}, {"commands", Json::array({rename})}}, 1);
        change({{"op", "save_document"}, {"id", "save-old"}, {"revision", 1u}}, 2);
        journal.close();
        REQUIRE(journal);
        fs::permissions(fixture.journal, fs::perms::owner_read | fs::perms::owner_write);
    }
    {
        Workspace workspace(fixture.options);
        const Client editor{workspace};
        // A pre-handoff journal cannot identify who held this token.
        // Leave it with the old participant and attach a distinct editor.
        CHECK(editor.session != "old-session");
        CHECK(workspace.status().at("drafts").at("pending").at("owner") == "editor");
        CHECK(workspace.status().at("commit_revision") == 0);
        CHECK(workspace.status().at("drafts").at("pending").at("document_saved") == true);
        CHECK(editor.plan().at("steps").empty());
        CHECK(npc::NpcStore(workspace.projectCache()).read(0)->name != "Archer");
        CHECK(npc::NpcStore(*workspace.projectView().cache).read(0)->name == "Archer");
        editor.run({{"op","take_over"},{"id","resume-pending"},{"draft","pending"},
                    {"revision",2u},{"generation",0u}});
        editor.run({{"op", "deliver"}, {"id", "accept-old"}, {"draft", "pending"}, {"revision", 3u}});
    }
    Workspace workspace(fixture.options);
    const Client editor{workspace};
    CHECK(workspace.status().at("commit_revision") == 1);
    CHECK(editor.plan().at("steps").size() == 1);
    CHECK(npc::NpcStore(workspace.projectCache()).read(0)->name == "Archer");
    CHECK(cacheFingerprint(fixture.source.root()) == source);
}

TEST_CASE("A long project can reopen, compensate and prepare a byte-identical full replay",
          "[forge][project-commit][worldbuilding-studio]") {
    const ProjectFixture fixture;
    const auto source = cacheFingerprint(fixture.source.root());
    const auto add = [](unsigned n) {
        return Json{{"op","deliver"},{"draft","entry-" + std::to_string(n)},
                    {"revision",1u},{"id","commit-" + std::to_string(n)}};
    };
    Json last, penultimate;
    {
        Workspace workspace(fixture.options);
        const Client editor{workspace};
        editor.makePair();
        editor.run(linkedCommit());
        const auto pinned = workspace.committedProjectView();
        for (unsigned n = 2; n <= 130; ++n) {
            const auto name = "entry-" + std::to_string(n);
            const Json model{{"ref","body"},{"kind","model"}};
            const Json fields{{"name",name},{"modelIds",Json::array({model})}};
            editor.open(name, {{"type","new_definition"},{"family","npc"}},
                        {{"type","definition.set"},{"fields",fields}});
            auto receipt = editor.run(add(n));
            REQUIRE(receipt.at("incremental") == true);
            REQUIRE(receipt.at("staged_steps") == 1);
            REQUIRE(receipt.at("assets").size() == n+1);
            REQUIRE(receipt.at("source_snapshot") == source);
            if (n == 129) penultimate = receipt;
            if (n == 130) last = receipt;
        }
        CHECK(npc::NpcStore(*pinned.cache).count() == 2);
        const auto status = editor.run({{"op","status"},{"compact",true}});
        CHECK(status.at("publication").at("steps") == 131);
        CHECK(status.at("publication").at("bytes") == editor.plan().dump().size());
        CHECK(status.at("drafts").empty());
        CHECK_FALSE(status.contains("commits"));
        const auto focused = editor.run({{"op","status"},{"compact",true},{"draft","entry-130"}});
        REQUIRE(focused.at("drafts").size() == 1);
        CHECK(focused.at("drafts").at("entry-130").at("delivered") == true);
        editor.run({{"op","prepare_release"},{"id","long-review"},{"commit_revision",130u}});
        CHECK(fixture.review().at("candidate_snapshot") == last.at("candidate_snapshot"));
        CHECK(fixture.review().at("plan") == editor.plan());
    }
    {
        Workspace workspace(fixture.options);
        const Client editor{workspace};
        CHECK(editor.run(add(130)) == last);
        CHECK(editor.run(add(129)) == penultimate);
        CHECK(workspace.status().at("committed_snapshot") == last.at("candidate_snapshot"));
        const auto undo = editor.run({{"op","compensate"},{"id","undo-130"},{"commit_revision",130u}});
        CHECK(undo.at("candidate_snapshot") == penultimate.at("candidate_snapshot"));
        CHECK(workspace.status().at("publication").at("bytes") == editor.plan().dump().size());
        CHECK(workspace.status().at("publication").at("steps") == 130);
        CHECK(editor.run(add(130)) == last);
        CHECK(fixture.review().is_null());
        CHECK(npc::NpcStore(workspace.projectCache()).count() == 130);
    }
    CHECK(cacheFingerprint(fixture.source.root()) == source);
}

TEST_CASE("An externally changed committed overlay cannot become the next project base",
          "[forge][project-commit][worldbuilding-studio]") {
    const ProjectFixture fixture;
    Workspace workspace(fixture.options);
    const Client editor{workspace};
    editor.makePair();
    editor.run(linkedCommit());
    editor.open("extra", {{"type","new_definition"},{"family","npc"}},
                {{"type","definition.set"},{"fields",{{"name","Extra"}}}});
    const auto current = workspace.committedProjectView();
    const auto file = current.cache->list().front().path.parent_path() / "main_file_cache.dat";
    const auto length = fs::file_size(file);
    std::ofstream(file, std::ios::binary | std::ios::app).put('\0');
    REQUIRE(fs::file_size(file) == length + 1);
    const auto failure = editor.run({{"op","deliver"},{"id","corrupt"},{"draft","extra"},{"revision",1u}}, false);
    CHECK(failure.at("category") == "conflict");
    CHECK(workspace.status().at("commit_revision") == 1);
    CHECK(workspace.status().at("drafts").at("extra").at("delivered") == false);
}

TEST_CASE("A commit exceeding remaining journal capacity leaves drafts usable",
          "[forge][project-commit][worldbuilding-studio]") {
    const ProjectFixture fixture;
    Workspace workspace(fixture.options);
    const Client editor{workspace};
    editor.makePair();
    const auto before = fs::file_size(fixture.journal);
    const auto limit = workspace.status().at("publication").at("max_journal_bytes").get<std::uintmax_t>();
    // A sparse extension simulates a full journal. Remove it before the successful write.
    fs::resize_file(fixture.journal, limit - 1);
    CHECK_THROWS_WITH(editor.run(linkedCommit()),
        "Commit exceeds remaining Forge journal capacity. Inspect publication.journal_bytes and use a smaller set.");
    fs::resize_file(fixture.journal, before);
    CHECK(workspace.status().at("commit_revision") == 0);
    CHECK(workspace.status().at("drafts").at("body").at("delivered") == false);
    CHECK(editor.run(linkedCommit()).at("commit_revision") == 1);
}

TEST_CASE("Private preview follows edits without changing pinned native views or recording a project commit",
          "[forge][project-commit][preview]") {
    const ProjectFixture fixture;
    const auto source = cacheFingerprint(fixture.source.root());
    Workspace workspace(fixture.options);
    const Client editor{workspace};
    editor.makePair();
    auto request = linkedCommit();
    request["op"] = "preview_set";
    const auto original = fs::file_size(fixture.journal);
    const auto first = editor.run(request);
    REQUIRE(first.at("committed") == false);
    CHECK(fs::file_size(fixture.journal) == original);
    CHECK(first.at("assets").size() == 2);
    checkPending(editor);
    const auto id = first.at("preview_id").get<std::uint64_t>();
    const auto author = first.at("owner").get<std::string>();
    const auto pinned = workspace.previewView(id,author);
    CHECK(npc::NpcStore(*pinned.cache).read(1)->name == "Scout");
    REQUIRE_THROWS_AS(workspace.previewView(id,"outsider"),ForgeError);
    editor.run({{"op","apply"},{"id","rename"},{"draft","actor"},{"revision",1u},
                {"commands",Json::array({{{"type","definition.set"},{"fields",{{"name","Guide"}}}}})}});
    REQUIRE(workspace.previewList().at(0).at("dirty") == true);
    CHECK(npc::NpcStore(*workspace.previewView(id,author).cache).read(1)->name == "Guide");
    CHECK(npc::NpcStore(*pinned.cache).read(1)->name == "Scout");
    CHECK(workspace.previewList().at(0).at("dirty") == false);
    // Stale preview and stale commit must both reject. A failed replacement
    // keeps the existing preview, without changing its ownership or ID.
    editor.run(request,false);
    editor.run(linkedCommit(),false);
    REQUIRE(workspace.previewList().size() == 1);
    editor.run({{"op","preview_clear"},{"preview_id",id}});
    CHECK(workspace.previewList().empty());
    REQUIRE_THROWS_AS(workspace.previewView(id,author),ForgeError);
    CHECK(npc::NpcStore(*pinned.cache).read(1)->name == "Scout");
    CHECK(cacheFingerprint(fixture.source.root()) == source);
}
