#include <array>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include "archive/ArchiveHashes.h"
#include "archive/ArchiveWriter.h"
#include "binary/ByteWriter.h"
#include "command/CommandWriter.h"
#include "live/LiveWorkspace.h"
#include "region/RegionStore.h"

namespace {
using namespace eld::forge;
using Json = nlohmann::json;
using RegionId = eld::assets::region::RegionId;
constexpr RegionId West = 0x5050;
constexpr RegionId East = 0x5150;

struct WorldFixture {
    std::filesystem::path root;

    WorldFixture() {
        using eld::archive::ArchiveWriter;
        using eld::archive::hashName;
        using eld::binary::CompressionType;
        using eld::cache::IndexId;
        constexpr auto raw = CompressionType::None;
        auto pattern = (std::filesystem::temp_directory_path() / "eldoria-project-world-XXXXXX").string();
        REQUIRE(::mkdtemp(pattern.data()));
        root = pattern;
        std::filesystem::create_directory(root / "cache");
        for (const auto suffix : {"dat", "idx0", "idx1", "idx2", "idx3", "idx4"}) {
            REQUIRE(std::ofstream(root / "cache" / (std::string("main_file_cache.") + suffix), std::ios::binary));
        }
        const eld::cache::Cache cache(root / "cache");
        auto config = cache.open(IndexId::Config);
        auto maps = cache.open(IndexId::Maps);
        const ArchiveWriter definitions{{
            {hashName("loc.dat"), {0, 1, 0}}, {hashName("loc.idx"), {0, 1, 0, 1}},
            {hashName("flo.dat"), {0, 1, 1, 0x86, 0xa5, 0x71, 0}}, {hashName("flo.idx"), {0, 1, 0, 5}}
        }};
        for (int id = 0; id < 5; ++id) {
            const auto data = id == 2 ? definitions.serialize() : std::vector<std::uint8_t>{0};
            REQUIRE(config.create({data, raw}) == id);
        }

        // Two adjacent regions with floor zero, elevation 32 ticks and empty scenery.
        eld::binary::ByteWriter terrain, index;
        for (int tile = 0; tile < 64 * 64; ++tile) {
            terrain.writeU8(82);
            terrain.writeU8(1);
            terrain.writeU8(32);
        }
        for (int tile = 0; tile < 3 * 64 * 64; ++tile) terrain.writeU8(0);
        for (const auto region : {West, East}) {
            index.writeU16(region);
            index.writeU16(maps.create({terrain.data(), CompressionType::Gzip}));
            index.writeU16(maps.create({{0}, CompressionType::Gzip}));
            index.writeU8(0);
        }
        const ArchiveWriter metadata{{
            {hashName("map_index"), index.data()},
            {hashName("map_version"), std::vector<std::uint8_t>(8)},
            {hashName("map_crc"), std::vector<std::uint8_t>(16)}
        }};
        REQUIRE(config.create({metadata.serialize(), raw}) == 5);
        REQUIRE(config.create({ArchiveWriter{}.serialize(), raw}) == 6);
    }

    ~WorldFixture() {
        std::error_code ignored;
        std::filesystem::remove_all(root, ignored);
    }

    LiveServiceOptions options() const {
        return {root / "cache", root / "state", root / "forge.sock", "builder", {}};
    }
};

void checkTerrain(const eld::cache::Cache& cache, int west, int east) {
    const eld::assets::region::RegionStore maps(cache);
    CHECK(maps.read(West)->tile(0, {12, 12}).height == -8 * west);
    CHECK(maps.read(East)->tile(0, {12, 12}).height == -8 * east);
}

CommandSequence sculpt(WorldTarget world, double x) {
    TerrainBrush brush;
    brush.radius = .25;
    brush.strength = .125;
    brush.constrainHeight = true;
    return {world, {WorldCommand{SculptTerrain{0, brush, {{x, 5132}}}}}};
}
}

TEST_CASE("A world has one recoverable document across explicit region expansion",
          "[forge][world-forge][project-view][document-identity]") {
    const WorldFixture fixture;
    std::string identity, peer;
    {
        live::Workspace workspace(fixture.options());
        const auto builder = workspace.localEditorSession();
        peer = workspace.run({{"op","join"}, {"agent","peer"}}).at("session").get<std::string>();
        const auto open = [&](const std::string& name, RegionId region) {
            return workspace.run({{"op","open"}, {"session",builder}, {"id","open-" + name}, {"draft",name},
                                  {"shared",true}, {"target",{{"type","world"}, {"regions",Json::array({region})}}}});
        };
        const auto first = open("town", West);
        INFO(first.dump());
        REQUIRE(first.at("ok") == true);
        identity = first.at("document_id").get<std::string>();
        REQUIRE(workspace.applyWorld(builder,"town",0,"west",sculpt({{West}},5132)).at("ok") == true);
        const auto oldView = workspace.projectView();
        INFO(Json(oldView.diagnostics).dump());
        REQUIRE(oldView.diagnostics.empty());
        checkTerrain(*oldView.cache, 34, 32);

        const auto denied = open("east", East);
        REQUIRE(denied.at("category") == "conflict");
        CHECK(denied.at("message").get<std::string>().find("expand_world") != std::string::npos);
        const auto expand = [&](const std::string& session, const std::string& id, std::uint64_t revision) {
            return workspace.run({{"op","expand_world"}, {"session",session}, {"id",id},
                                  {"draft","town"}, {"revision",revision}, {"regions",Json::array({East})}});
        };
        CHECK(expand(peer,"unauthorized",1).at("category") == "conflict");
        CHECK(expand(builder,"stale",0).at("category") == "conflict");
        CHECK(workspace.projectRevision() == oldView.revision);
        const auto expanded = expand(builder,"expand",1);
        INFO(expanded.dump());
        REQUIRE(expanded.at("ok") == true);
        CHECK(expanded.at("revision") == 2);
        CHECK(expanded.at("document_id") == identity);
        const auto subset = open("from-browser", East);
        REQUIRE(subset.at("ok") == true);
        CHECK(subset.at("reused") == true);
        CHECK(subset.at("draft") == "town");
        CHECK(subset.at("document_id") == identity);
        CHECK(workspace.status().at("active_documents") == 1);

        REQUIRE(workspace.applyWorld(peer,"town",2,"east",sculpt({{West, East}},5196)).at("ok") == true);
        const auto current = workspace.projectView();
        INFO(Json(current.diagnostics).dump());
        REQUIRE(current.diagnostics.empty());
        CHECK(current.revision > oldView.revision);
        checkTerrain(*current.cache, 34, 34);
        checkTerrain(*oldView.cache, 34, 32);
        checkTerrain(workspace.projectCache(), 32, 32);
    }
    live::Workspace recovered(fixture.options());
    const auto status = recovered.status();
    REQUIRE(status.at("active_documents") == 1);
    const auto& world = status.at("drafts").at("town");
    CHECK(world.at("document_id") == identity);
    CHECK(world.at("revision") == 3);
    CHECK(world.at("target").at("regions") == Json::array({West, East}));
    const auto view = recovered.projectView();
    REQUIRE(view.diagnostics.empty());
    checkTerrain(*view.cache, 34, 34);
    const auto undo = recovered.run({{"op","undo"}, {"session",peer}, {"draft","town"},
                                     {"id","undo-east"}, {"revision",std::uint64_t{3}}});
    REQUIRE(undo.at("ok") == true);
    const auto restored = recovered.projectView();
    REQUIRE(restored.diagnostics.empty());
    checkTerrain(*restored.cache, 34, 32);
    checkTerrain(*view.cache, 34, 34);
    checkTerrain(eld::cache::Cache(fixture.root / "cache"), 32, 32);
}

TEST_CASE("World snapshots and captures follow a working floor and its undo", "[forge][project-view]") {
    const WorldFixture fixture;
    live::Workspace workspace(fixture.options());
    const auto token = workspace.localEditorSession();
    const auto open = [&](const char* draft, Json target) {
        const auto reply = workspace.run({{"op","open"}, {"session",token}, {"id",std::string("start-")+draft},
            {"draft",draft}, {"target",target}, {"shared",true}});
        INFO(reply.dump());
        REQUIRE(reply.at("ok") == true);
    };
    open("town", {{"type","world"}, {"regions",Json::array({West})}});
    open("floor", {{"type","definition"}, {"family","floor"}, {"id",0}});
    const auto color = [&] {
        const auto scene = workspace.prepareCapture({{"draft","town"},
            {"capture",{{"style","software_preview"}, {"region",std::uint16_t{West}}}}}).first;
        const auto& value = scene.scene.objects.at(0).model->meshes.at(0).vertices.at(0).color;
        return std::array{value.x,value.y,value.z};
    };
    const auto before = color();
    const auto change = workspace.run({{"op","apply"}, {"session",token}, {"draft","floor"},
        {"id","recolor"}, {"revision",std::uint64_t{0}}, {"commands",Json::array({
            {{"type","definition.set"}, {"fields",{{"rgb",0xff0011}}}}
        })}});
    INFO(change.dump());
    REQUIRE(change.at("ok") == true);
    REQUIRE(workspace.projectView().diagnostics.empty());
    CHECK(color() != before);
    REQUIRE(workspace.run({{"op","undo"}, {"session",token}, {"draft","floor"},
        {"id","restore"}, {"revision",std::uint64_t{1}}}).at("ok") == true);
    CHECK(color() == before);
}

TEST_CASE("World commits freeze terrain and subsequent edits start at the last committed height",
          "[forge][world-forge][project-commit]") {
    const WorldFixture fixture;
    const auto release = [](live::Workspace& workspace) {
        return workspace.run({{"op","export-plan"}, {"session",workspace.localEditorSession()}}).at("plan");
    };
    const auto deliver = [](live::Workspace& workspace, std::uint64_t revision, const char* id) {
        const auto reply = workspace.run({{"op","deliver"}, {"session",workspace.localEditorSession()},
                                          {"draft","town"}, {"revision",revision}, {"id",id}});
        INFO(reply.dump());
        REQUIRE(reply.at("ok") == true);
        CHECK(reply.at("revision") == revision + 1);
        const auto current = workspace.worldRevision();
        REQUIRE(current.has_value());
        CHECK(current->name == "town");
        CHECK(current->revision == revision + 1);
        CHECK(workspace.status().at("active_documents") == 1);
    };

    Json first, second;
    {
        live::Workspace workspace(fixture.options());
        const auto builder = workspace.localEditorSession();
        const auto opened = workspace.run({{"op","open"}, {"session",builder}, {"id","open-town"},
            {"draft","town"}, {"shared",true}, {"target",{{"type","world"}, {"regions",Json::array({West})}}}});
        REQUIRE(opened.at("ok") == true);
        REQUIRE(workspace.applyWorld(builder,"town",0,"west-1",sculpt({{West}},5132)).at("ok") == true);
        CHECK(release(workspace).at("steps").empty());
        checkTerrain(workspace.projectCache(), 32, 32);

        deliver(workspace, 1, "commit-1");
        CHECK(workspace.status().at("commit_revision") == 1);
        first = release(workspace);
        REQUIRE(first.at("steps").size() == 1);
        CHECK(first.at("steps").front().at("recipe").at("target").at("type") == "world");
        checkTerrain(workspace.projectCache(), 34, 32);
        const auto pinned = workspace.projectView();
        checkTerrain(*pinned.cache, 34, 32);

        REQUIRE(workspace.applyWorld(builder,"town",2,"west-2",sculpt({{West}},5132)).at("ok") == true);
        CHECK(release(workspace) == first);
        checkTerrain(*workspace.projectView().cache, 36, 32);
        checkTerrain(*pinned.cache, 34, 32);
        checkTerrain(workspace.projectCache(), 34, 32);
    }
    {
        live::Workspace resumed(fixture.options());
        CHECK(release(resumed) == first);
        checkTerrain(resumed.projectCache(), 34, 32);
        checkTerrain(*resumed.projectView().cache, 36, 32);
        deliver(resumed, 3, "commit-2");
        CHECK(resumed.status().at("commit_revision") == 2);
        second = release(resumed);
        REQUIRE(second.at("steps").size() == 2);
        CHECK(second.at("steps").front() == first.at("steps").front());
        CHECK(second.at("steps").back().at("commit") == 2);
        checkTerrain(resumed.projectCache(), 36, 32);
    }
    live::Workspace recovered(fixture.options());
    CHECK(release(recovered) == second);
    CHECK(recovered.status().at("commit_revision") == 2);
    checkTerrain(recovered.projectCache(), 36, 32);
    checkTerrain(*recovered.projectView().cache, 36, 32);
    CHECK(recovered.status().at("compensation_target") == 2);
    const auto compensated = recovered.run({{"op","compensate"}, {"id","undo-town"},
        {"session",recovered.localEditorSession()}, {"commit_revision",2u}});
    REQUIRE(compensated.at("ok") == true);
    CHECK(recovered.status().at("compensation_target") == 1);
    CHECK(release(recovered) == first);
    checkTerrain(recovered.projectCache(), 34, 32);
    CHECK(recovered.worldRevision()->revision == 5);
    CHECK(recovered.applyWorld(recovered.localEditorSession(),"town",4,"stale",sculpt({{West}},5132)).at("ok") == false);
    REQUIRE(recovered.applyWorld(recovered.localEditorSession(),"town",5,"valid",sculpt({{West}},5132)).at("ok") == true);
    const auto blocked = recovered.run({{"op","compensate"}, {"id","protect-new-work"},
        {"session",recovered.localEditorSession()}, {"commit_revision",3u}});
    CHECK(blocked.at("category") == "conflict");
    checkTerrain(recovered.projectCache(), 34, 32);
    checkTerrain(*recovered.projectView().cache, 36, 32);
    checkTerrain(eld::cache::Cache(fixture.root / "cache"), 32, 32);
}

TEST_CASE("Taking over a reserved region leaves other world edits available to the builder",
          "[forge][world-forge][handoff]") {
    const WorldFixture fixture;
    const WorldTarget target{{West, East}};
    const auto commands = [&](double x) {
        return Json::parse(CommandWriter{}.write(sculpt(target,x))).at("commands");
    };
    const auto west = commands(5132);
    const auto east = commands(5196);
    const auto key = std::to_string(West);
    std::string builder, editor, human;
    std::uint64_t generation{};
    {
        live::Workspace workspace(fixture.options());
        builder = workspace.run({{"op","join"},{"agent","builder"}}).at("session").get<std::string>();
        editor = workspace.localEditorSession();
        human = workspace.status().at("local_editor").get<std::string>();
        REQUIRE(builder != editor);
        const auto town = [&] { return workspace.status().at("drafts").at("town"); };
        const auto change = [&](const std::string& session, Json request, bool expected = true) {
            request["session"] = session;
            request["draft"] = "town";
            const auto reply = workspace.run(request);
            INFO(request.at("id").dump() << " returned " << reply.dump());
            REQUIRE(reply.at("ok") == expected);
            if (!expected) CHECK(reply.at("category") == "conflict");
        };
        change(builder,{{"op","open"},{"id","open-town"},{"shared",true},
                        {"target",{{"type","world"},{"regions",target.regions}}}});
        change(builder,{{"op","apply"},{"id","sculpt-west"},{"revision",0u},{"commands",west}});
        change(builder,{{"op","reservations"},{"id","enable"},{"revision",1u},{"enabled",true}});
        change(builder,{{"op","reserve_region"},{"id","reserve-west"},{"revision",2u},
                        {"generation",town().at("generation")},{"region",West},{"assignee","builder"}});
        const auto before = town();
        change(editor,{{"op","take_over"},{"id","claim-west"},{"revision",3u},
                       {"generation",before.at("generation")},{"region",West}});
        const auto claimed = town();
        REQUIRE(claimed.at("revision") == 4);
        CHECK(claimed.at("owner") == "builder");
        CHECK(claimed.at("reservations").at(key) == human);
        generation = claimed.at("generation").get<std::uint64_t>();
        CHECK(generation == before.at("generation").get<std::uint64_t>() + 1);
        CHECK(claimed.at("transaction_authors") == before.at("transaction_authors"));

        // The builder owns the world and authored this transaction. Neither
        // fact allows undo or a fresh edit across a transferred reservation.
        change(builder,{{"op","reserve_region"},{"id","clear-west"},{"revision",4u},
                        {"generation",generation},{"region",West},{"assignee",nullptr}},false);
        change(builder,{{"op","reservations"},{"id","disable"},{"revision",4u},
                        {"generation",generation},{"enabled",false}},false);
        change(builder,{{"op","deliver"},{"id","deliver-all"},{"revision",4u},{"generation",generation}},false);
        change(builder,{{"op","undo"},{"id","undo-west"},{"revision",4u},{"generation",generation}},false);
        change(builder,{{"op","apply"},{"id","late-west"},{"revision",4u},
                        {"generation",generation},{"commands",west}},false);
        auto both = east;
        both.push_back(west.front());
        change(builder,{{"op","apply"},{"id","both"},{"revision",4u},
                        {"generation",generation},{"commands",both}},false);
        CHECK(town() == claimed);
        checkTerrain(*workspace.projectView().cache,34,32);
        change(builder,{{"op","apply"},{"id","edit-east"},{"revision",4u},
                        {"generation",generation},{"commands",east}});
        checkTerrain(*workspace.projectView().cache,34,34);
        const auto local = workspace.applyWorld(editor,"town",5,"edit-west",sculpt(target,5132));
        INFO(local.dump());
        REQUIRE(local.at("ok") == true);
        checkTerrain(*workspace.projectView().cache,36,34);
        CHECK(town().at("owner") == "builder");
        CHECK(town().at("reservations").at(key) == human);
    }

    live::Workspace recovered(fixture.options());
    CHECK(recovered.localEditorSession() == editor);
    const auto restored = recovered.status().at("drafts").at("town");
    CHECK(restored.at("revision") == 6);
    CHECK(restored.at("generation") == generation);
    CHECK(restored.at("reservations").at(key) == human);
    const auto denied = recovered.run({{"op","apply"},{"id","reconnected-west"},{"session",builder},
        {"draft","town"},{"revision",6u},{"generation",generation},{"commands",west}});
    CHECK(denied.at("category") == "conflict");
    checkTerrain(*recovered.projectView().cache,36,34);
    checkTerrain(recovered.projectCache(),32,32);

    // Hand back the region, then take it again with a single manual stroke.
    const auto returned = recovered.run({{"op","take_over"},{"id","return-west"},{"session",editor},
        {"draft","town"},{"revision",6u},{"generation",generation},{"region",West},{"assignee","builder"}});
    REQUIRE(returned.at("ok") == true);
    CHECK(returned.at("reservations").at(key) == "builder");
    CHECK(returned.at("generation") == generation + 1);
    const auto late = recovered.applyWorld(editor,"town",6,"late-local",sculpt(target,5132));
    REQUIRE(late.at("category") == "conflict");
    const auto direct = recovered.applyWorld(editor,"town",7,"direct-west",sculpt(target,5132));
    REQUIRE(direct.at("ok") == true);
    CHECK(direct.at("owner") == "builder");
    CHECK(direct.at("generation") == generation + 2);
    CHECK(direct.at("revision") == 8);
    CHECK(direct.at("handoff").at("region") == West);
    CHECK(direct.at("handoff").at("new_owner") == human);
    checkTerrain(*recovered.projectView().cache,38,34);

    // The world builder may not seize a delegated reservation from its new holder.
    recovered.run({{"op","join"},{"agent","peer"}});
    const auto passed = recovered.run({{"op","take_over"},{"id","pass-west"},{"session",editor},
        {"draft","town"},{"revision",8u},{"generation",generation+2},{"region",West},{"assignee","peer"}});
    REQUIRE(passed.at("ok") == true);
    const auto reclaim = recovered.run({{"op","take_over"},{"id","claim-peer"},{"session",builder},
        {"draft","town"},{"revision",9u},{"generation",generation+3},{"region",West}});
    CHECK(reclaim.at("category") == "conflict");
    CHECK(recovered.status().at("drafts").at("town").at("reservations").at(key) == "peer");
}
