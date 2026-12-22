#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <set>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include "archive/ArchiveHashes.h"
#include "archive/ArchiveWriter.h"
#include "live/DocumentIdentity.h"
#include "live/LiveWorkspace.h"

namespace {
using namespace eld::forge;
using namespace eld::forge::live;
using Json = nlohmann::json;

struct IdentityFixture {
    std::filesystem::path root;

    IdentityFixture() {
        auto pattern = (std::filesystem::temp_directory_path() / "eldoria-identity-XXXXXX").string();
        REQUIRE(::mkdtemp(pattern.data()));
        root = pattern;
        for (const auto suffix : {"dat", "idx0", "idx1", "idx2", "idx3", "idx4"}) {
            REQUIRE(std::ofstream(root / (std::string("main_file_cache.") + suffix), std::ios::binary));
        }
        auto config = eld::cache::Cache(root).open(eld::cache::IndexId::Config);
        constexpr auto raw = eld::binary::CompressionType::None;
        REQUIRE(config.create({{0}, raw}) == 0);
        REQUIRE(config.create({{0}, raw}) == 1);
        eld::archive::ArchiveWriter writer;
        writer.add({eld::archive::hashName("npc.dat"), {0, 1, 0}});
        writer.add({eld::archive::hashName("npc.idx"), {0, 1, 0, 1}});
        REQUIRE(config.create({writer.serialize(), raw}) == 2);
    }

    ~IdentityFixture() {
        std::error_code ignored;
        std::filesystem::remove_all(root, ignored);
    }

    LiveServiceOptions options() const {
        return {root, root / "state", root / "forge.sock", "editor", {}};
    }
};

const Json npcTarget{{"type","definition"}, {"family","npc"}, {"id",0}};

Json openDocument(Workspace& workspace, const std::string& token, const std::string& id,
                  const std::string& name, const Json& target, bool shared = true) {
    return workspace.run({{"op","open"}, {"session",token}, {"id",id}, {"draft",name},
                          {"shared",shared}, {"document",true}, {"target",target}});
}

}

TEST_CASE("Native document identity includes the profile, snapshot, family and full subresource",
          "[unit][forge][document-identity]") {
    using eld::assets::image::SpriteArchive;
    const CommandTarget model = ModelTarget{StoredModel{0}};
    const CommandTarget texture = ImageTarget{TextureTarget{0}};
    const CommandTarget npc = DefinitionTarget{DefinitionFamily::Npc, 0, {}};
    const CommandTarget frame = animation::FrameTarget{0};
    const CommandTarget world = WorldTarget{{13107}};
    const std::vector<CommandTarget> targets{
        model, texture, npc, frame, world, ModelTarget{StoredModel{1}},
        DefinitionTarget{DefinitionFamily::Item, 0, {}}, ImageTarget{TitleBackground{}},
        ImageTarget{SpriteTarget{SpriteArchive::Title, 0, 0}},
        ImageTarget{SpriteTarget{SpriteArchive::Media, 0, 0}},
        ImageTarget{SpriteTarget{SpriteArchive::Media, 0, 1}},
        ImageTarget{SpriteTarget{SpriteArchive::Media, 1, 0}}
    };
    std::set<std::string> keys;
    for (const auto& target : targets) {
        const auto key = nativeDocumentKey(target);
        REQUIRE(key);
        REQUIRE(keys.insert(*key).second);
        const auto identity = documentIdentity("317", "cache-a", target, "editor");
        CHECK(identity == documentIdentity("317", "cache-a", target, "agent"));
        CHECK(identity != documentIdentity("317", "cache-b", target, "editor"));
        CHECK(identity != documentIdentity("osrs", "cache-a", target, "editor"));
    }
    CHECK(nativeDocumentKey(world) == nativeDocumentKey(WorldTarget{{13107, 13108}}));
    CHECK(nativeDocumentKey(model) == nativeDocumentKey(ModelTarget{ImportedModel{"mesh.obj", 0}}));
    CHECK(documentIdentity("a/b", "c", npc, "draft") != documentIdentity("a", "b/c", npc, "draft"));
}

TEST_CASE("Copies and new targets retain independent temporary identities",
          "[unit][forge][document-identity]") {
    const std::vector<CommandTarget> targets{
        ModelTarget{NewModel{}}, ModelTarget{FittedModel{0, 1}}, ModelTarget{ImportedModel{"mesh.obj", {}}},
        DefinitionTarget{DefinitionFamily::Npc, {}, 0}, DefinitionTarget{DefinitionFamily::Npc, {}, {}},
        animation::FrameTarget{}, ImageTarget{BlankImage{8, 8, {}, NewTexture{}}},
        ImageTarget{ImportedImage{"texture.png", NewTexture{}}}
    };
    for (const auto& target : targets) {
        CHECK_FALSE(nativeDocumentKey(target));
        const auto id = documentIdentity("317", "source", target, "first");
        CHECK(id != documentIdentity("317", "source", target, "second"));
        CHECK(id != documentIdentity("317", "other-source", target, "first"));
    }
}

TEST_CASE("Reopening a shared native document returns its canonical draft and current revision",
          "[forge][document-identity]") {
    const IdentityFixture fixture;
    std::string identity, agent;
    {
        Workspace workspace(fixture.options());
        const auto owner = workspace.localEditorSession();
        agent = workspace.run({{"op","join"}, {"agent","builder"}}).at("session").get<std::string>();
        const auto opened = openDocument(workspace, owner, "open", "npc-tab", npcTarget);
        REQUIRE(opened.at("ok") == true);
        REQUIRE(opened.at("draft") == "npc-tab");
        identity = opened.at("document_id").get<std::string>();
        REQUIRE_FALSE(identity.empty());
        CHECK(workspace.sharedDocument(DefinitionTarget{DefinitionFamily::Npc, 0, {}}) == "npc-tab");
        const Json different{{"type","new_definition"}, {"family","item"}};
        const auto collision = openDocument(workspace, owner, "collision", "npc-tab", different);
        REQUIRE(collision.at("ok") == false);
        CHECK(collision.at("category") == "conflict");
        const auto edit = workspace.run({{"op","apply"}, {"id","name"}, {"session",owner},
            {"draft","npc-tab"}, {"revision",std::uint64_t{0}}, {"commands",Json::array({
                {{"type","definition.set"}, {"fields",{{"name","Archer"}}}}
            })}});
        REQUIRE(edit.at("ok") == true);
        const auto same = openDocument(workspace, owner, "reopen", "npc-tab", npcTarget);
        REQUIRE(same.at("ok") == true);
        CHECK(same.at("reused") == true);
        const auto other = openDocument(workspace, agent, "related", "from-browser", npcTarget);
        REQUIRE(other.at("ok") == true);
        CHECK(other.at("reused") == true);
        CHECK(other.at("draft") == "npc-tab");
        CHECK(other.at("document_id") == identity);
        CHECK(other.at("revision") == 1);
        CHECK(other.at("owner") == opened.at("owner"));
        const auto status = workspace.status();
        REQUIRE(status.at("drafts").size() == 1);
        CHECK(status.at("drafts").at("npc-tab").at("document_id") == identity);
        for (const auto& participant : status.at("agents")) {
            if (participant.at("agent") == "builder") CHECK(participant.at("active_draft") == "npc-tab");
        }
        const auto copyTarget = Json{{"type","duplicate_definition"}, {"family","npc"}, {"source_id",0}};
        const auto copy = openDocument(workspace, owner, "copy-first", "first", copyTarget);
        const auto next = openDocument(workspace, owner, "copy-second", "second", copyTarget);
        REQUIRE(copy.at("ok") == true);
        REQUIRE(next.at("ok") == true);
        CHECK(copy.at("document_id") != identity);
        CHECK(copy.at("document_id") != next.at("document_id"));
        CHECK(workspace.status().at("drafts").size() == 3);
    }
    Workspace recovered(fixture.options());
    const auto status = recovered.status();
    REQUIRE(status.at("drafts").size() == 3);
    for (const auto& participant : status.at("agents")) {
        if (participant.at("agent") == "builder") CHECK(participant.at("active_draft") == "npc-tab");
    }
    const auto reopened = openDocument(recovered, agent, "retry", "third-name", npcTarget);
    REQUIRE(reopened.at("ok") == true);
    CHECK(reopened.at("draft") == "npc-tab");
    CHECK(reopened.at("document_id") == identity);
    CHECK(reopened.at("revision") == 1);
    CHECK(recovered.status().at("drafts").size() == 3);
}

TEST_CASE("Private native drafts cannot be claimed or bypassed through another name",
          "[forge][document-identity]") {
    const IdentityFixture fixture;
    Workspace workspace(fixture.options());
    const auto owner = workspace.localEditorSession();
    const auto agent = workspace.run({{"op","join"}, {"agent","builder"}}).at("session").get<std::string>();
    const auto one = openDocument(workspace, owner, "open", "personal", npcTarget, false);
    REQUIRE(one.at("ok") == true);
    const auto mine = openDocument(workspace, owner, "again", "different-name", npcTarget, false);
    REQUIRE(mine.at("ok") == true);
    CHECK(mine.at("draft") == "personal");
    CHECK(mine.at("shared") == false);
    CHECK_FALSE(workspace.sharedDocument(DefinitionTarget{DefinitionFamily::Npc, 0, {}}));
    const auto denied = openDocument(workspace, agent, "claim", "my-copy", npcTarget);
    REQUIRE(denied.at("ok") == false);
    CHECK(denied.at("category") == "conflict");
    const auto drafts = workspace.status().at("drafts");
    REQUIRE(drafts.size() == 1);
    CHECK(drafts.at("personal").at("shared") == false);
}

TEST_CASE("Sealed deliveries free capacity while keeping their export history", "[forge][document-identity]") {
    const IdentityFixture fixture;
    Json savedPlan;
    unsigned capacity = 0;
    std::string identity;
    const DefinitionTarget npc{DefinitionFamily::Npc, 0, {}};
    {
        Workspace workspace(fixture.options());
        const auto owner = workspace.localEditorSession();
        const auto first = openDocument(workspace, owner, "open", "npc", npcTarget);
        REQUIRE(first.at("ok") == true);
        identity = first.at("document_id").get<std::string>();
        const Json create{{"type","new_definition"}, {"family","npc"}};
        capacity = workspace.status().at("max_active_documents").get<unsigned>();
        REQUIRE(capacity >= 64);
        for (unsigned i = 1; i < capacity; ++i) {
            const auto name = "draft-" + std::to_string(i);
            REQUIRE(openDocument(workspace, owner, name, name, create).at("ok") == true);
        }
        REQUIRE(workspace.status().at("active_documents") == capacity);
        const auto overflow = openDocument(workspace, owner, "too-many", "another", create);
        REQUIRE(overflow.at("ok") == false);
        CHECK(overflow.at("category") == "conflict");
        const auto again = openDocument(workspace, owner, "reopen", "browser", npcTarget);
        REQUIRE(again.at("ok") == true);
        CHECK(again.at("draft") == "npc");
        CHECK(workspace.status().at("drafts").size() == capacity);

        const auto edit = workspace.run({{"op","apply"}, {"id","name"}, {"session",owner},
            {"draft","npc"}, {"revision",std::uint64_t{0}}, {"commands",Json::array({
                {{"type","definition.set"}, {"fields",{{"name","Guard"}}}}
            })}});
        REQUIRE(edit.at("ok") == true);
        const auto receipt = workspace.run({{"op","deliver"}, {"session",owner}, {"id","deliver"},
            {"draft","npc"}, {"revision",std::uint64_t{1}}});
        INFO(receipt.dump());
        REQUIRE(receipt.at("ok") == true);
        CHECK(workspace.status().at("active_documents") == capacity - 1);
        CHECK(workspace.status().at("drafts").at("npc").at("delivered") == true);
        CHECK_FALSE(workspace.sharedDocument(npc));
        savedPlan = workspace.run({{"op","export-plan"}, {"session",owner}}).at("plan");
        REQUIRE(savedPlan.at("steps").size() == 1);
        CHECK(savedPlan.at("steps").at(0).at("name") == "npc");

        const auto current = openDocument(workspace, owner, "revisit", "new-tab", npcTarget);
        REQUIRE(current.at("ok") == true);
        CHECK(current.at("draft") == "new-tab");
        CHECK(current.at("document_id") == identity);
        CHECK(current.at("revision") == 0);
        CHECK(workspace.status().at("active_documents") == capacity);
        CHECK(workspace.sharedDocument(npc) == "new-tab");
    }
    Workspace recovered(fixture.options());
    const auto owner = recovered.localEditorSession();
    const auto status = recovered.status();
    CHECK(status.at("active_documents") == capacity);
    CHECK(status.at("drafts").at("npc").at("delivered") == true);
    CHECK(recovered.sharedDocument(npc) == "new-tab");
    CHECK(recovered.run({{"op","export-plan"}, {"session",owner}}).at("plan") == savedPlan);
    const auto history = recovered.run({{"op","export"}, {"session",owner}, {"draft","npc"}});
    CHECK(history.at("recipe") == savedPlan.at("steps").at(0).at("recipe"));
    const auto active = openDocument(recovered, owner, "recovered", "linked", npcTarget);
    CHECK(active.at("draft") == "new-tab");
    CHECK(active.at("document_id") == identity);
}
