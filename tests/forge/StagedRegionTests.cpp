#include <filesystem>
#include <fstream>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include "../support/CacheFixture.h"
#include "archive/ArchiveHashes.h"
#include "archive/ArchiveWriter.h"
#include "capture/DraftCheckpoint.h"
#include "command/CommandReader.h"
#include "command/CommandWriter.h"
#include "command/StagedInput.h"
#include "inspection/WorldInspection.h"
#include "live/AssetActions.h"
#include "live/LiveWorkspace.h"
#include "publication/CacheFingerprint.h"
#include "region/RegionDecoder.h"
#include "region/RegionEncoder.h"
#include "region/RegionStore.h"

namespace {
using namespace eld;
using namespace eld::forge;
using namespace eld::assets::region;
using Json = nlohmann::json;
namespace fs = std::filesystem;
constexpr RegionId Destination = 0x5050;

struct RegionFixture {
    test::CacheFixture source;
    test::TemporaryDirectory state{"eldoria-staged-region"};
    Region region{.id = Destination};

    RegionFixture() {
        using archive::ArchiveWriter;
        using archive::hashName;
        constexpr auto raw = binary::CompressionType::None;
        const auto cache = source.cache();
        auto config = cache.open(cache::IndexId::Config);
        const ArchiveWriter definitions{{
            {hashName("loc.dat"), {0,1,0}}, {hashName("loc.idx"), {0,1,0,1}},
            {hashName("flo.dat"), {0,1,1,0x86,0xa5,0x71,0}}, {hashName("flo.idx"), {0,1,0,5}}
        }};
        const ArchiveWriter metadata{{
            {hashName("map_index"), {}}, {hashName("map_version"), {}}, {hashName("map_crc"), {}}
        }};
        for (int id = 0; id < 5; ++id) {
            const auto data = id == 2 ? definitions.serialize() : std::vector<std::uint8_t>{0};
            REQUIRE(config.create({data,raw}) == id);
        }
        REQUIRE(config.create({metadata.serialize(),raw}) == 5);
        REQUIRE(config.create({ArchiveWriter{}.serialize(),raw}) == 6);
        for (auto& tile : region.tiles) tile.height = -256;
        region.tile(0,{12,12}).underlay = 1;
        region.locations.push_back({0,0,{17,21},10,1});
    }

    LiveServiceOptions options() const {
        return {source.root(),state.path(),state.path() / "forge.sock","builder",{}};
    }
};

Json pairCommand(const RegionPayloads& bytes) {
    return {{"type","import_region"},{"id",Destination},
            {"terrain",StagedInput{"terrain",bytes.terrain}.describe()},
            {"locations",StagedInput{"locations",bytes.locations}.describe()}};
}

Json target() {
    return {{"type","world"},{"regions",Json::array({Destination})}};
}

CommandSequence parse(const Json& command) {
    return CommandReader{}.read(Json{{"format","eldoria.forge"},{"version",1},{"target",target()},
        {"commands",Json::array({command})}}.dump());
}

void writeFile(const fs::path& path, const std::vector<std::uint8_t>& bytes) {
    REQUIRE(std::ofstream(path,std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()),bytes.size()));
}

Json send(live::Workspace& workspace, const std::string& op, const std::string& id,
          std::uint64_t revision, Json args = Json::object(), bool ok = true) {
    args.update({{"op",op},{"id",id},{"session",workspace.localEditorSession()},
                 {"draft","district"},{"revision",revision}});
    const auto reply = workspace.run(args);
    INFO(reply.value("message",""));
    REQUIRE(reply.at("ok") == ok);
    return reply;
}
}

TEST_CASE("World recipes stage both map streams and reject mismatched descriptors",
          "[forge][asset-actions][staged-input][world-forge]") {
    const RegionFixture fixture;
    const auto encoded = RegionEncoder{}.encode(fixture.region);
    const auto valid = pairCommand(encoded);
    auto staged = parse(valid);
    CommandReader::resolveImports(staged,fixture.state.path());
    const auto& pair = std::get<ImportRegion>(std::get<WorldCommand>(staged.commands.at(0)));
    REQUIRE(pair.selfContained());
    CHECK(Json::parse(CommandWriter{}.write(staged)).at("commands").at(0) == valid);
    CHECK(recipeFingerprint(staged) == contentFingerprint(CommandWriter{}.write(staged)));

    DraftCheckpoint checkpoint{"pair",cacheFingerprint(fixture.source.root()),1u,Destination,0,"Staged region",staged};
    const auto restored = readDraftCheckpoint(writeDraftCheckpoint(checkpoint));
    CHECK(recipeFingerprint(restored.recipe) == recipeFingerprint(staged));
    CHECK(WorldInspection(fixture.source.cache(),restored.recipe).session().sourceRegion(Destination) == fixture.region);

    auto bad = valid;
    std::swap(bad["terrain"],bad["locations"]);
    CHECK_THROWS_AS(parse(bad),ForgeError);
    bad = valid;
    bad["terrain"]["content_id"] = "invalid";
    CHECK_THROWS_AS(parse(bad),ForgeError);
    bad = valid;
    bad["locations"] = "locations.bin";
    CHECK_THROWS_AS(parse(bad),ForgeError);
    bad = valid;
    bad["terrain"] = "terrain.bin";
    CHECK_THROWS_AS(parse(bad),ForgeError);

    // Standalone recipes can still name local files, but observation cannot.
    bad["locations"] = "locations.bin";
    auto offline = parse(bad);
    CommandReader::resolveImports(offline,fixture.state.path());
    writeFile(fixture.state.path() / "terrain.bin",encoded.terrain);
    writeFile(fixture.state.path() / "locations.bin",encoded.locations);
    CHECK(WorldInspection(fixture.source.cache(),offline).session().sourceRegion(Destination) == fixture.region);
    checkpoint.recipe = offline;
    CHECK_THROWS_AS(writeDraftCheckpoint(checkpoint),ForgeError);
}

TEST_CASE("A staged region survives input removal, draft restart, undo and project commit",
          "[forge][asset-actions][staged-input][world-forge]") {
    const RegionFixture fixture;
    const auto encoded = RegionEncoder{}.encode(fixture.region);
    const auto original = cacheFingerprint(fixture.source.root());
    const auto terrain = fixture.state.path() / "terrain.bin";
    const auto locations = fixture.state.path() / "locations.bin";
    writeFile(terrain,encoded.terrain);
    writeFile(locations,encoded.locations);
    const Json command{{"type","import_region"},{"id",Destination},
                       {"terrain",StagedInput::load(terrain,"terrain").describe()},
                       {"locations",StagedInput::load(locations,"locations").describe()}};
    {
        live::Workspace workspace(fixture.options());
        send(workspace,"open","open",0,{{"target",target()},{"shared",true}});
        const auto initial = workspace.projectRevision();
        const auto reject = [&](Json bad, const char* name) {
            send(workspace,"apply",name,0,{{"commands",Json::array({bad})}},false);
            CHECK(workspace.projectRevision() == initial);
            CHECK(workspace.worldRevision()->revision == 0);
            CHECK_FALSE(workspace.worldInspection("district").session().terrainSnapshot(Destination));
        };
        reject({{"type","import_region"},{"id",Destination},{"terrain",terrain.string()},
                {"locations",locations.string()}},"raw-paths");
        auto bad = command;
        bad["terrain"] = StagedInput{"terrain",{0}}.describe();
        reject(bad,"truncated-terrain");
        bad = command;
        bad["locations"] = StagedInput{"locations",{0,0}}.describe();
        reject(bad,"trailing-locations");
        auto wrong = fixture.region;
        wrong.locations.front().definitionId = 1;
        reject(pairCommand(RegionEncoder{}.encode(wrong)),"missing-location");
        wrong = fixture.region;
        wrong.tile(0,{12,12}).underlay = 2;
        reject(pairCommand(RegionEncoder{}.encode(wrong)),"missing-floor");
        send(workspace,"apply","stage",0,{{"commands",Json::array({command})}});
        const auto& session = workspace.worldInspection("district").session();
        CHECK(session.sourceRegion(Destination) == fixture.region);
        CHECK_FALSE(RegionStore(workspace.projectCache()).contains(Destination));
        CHECK(*RegionStore(*workspace.projectView().cache).read(Destination) == fixture.region);
    }
    writeFile(terrain,{1,2,3});
    REQUIRE(fs::remove(locations));
    {
        live::Workspace reopened(fixture.options());
        const auto payloads = reopened.worldInspection("district").session().exportRegion(Destination);
        CHECK(payloads.terrain == encoded.terrain);
        CHECK(payloads.locations == encoded.locations);
        send(reopened,"undo","undo",1);
        CHECK_FALSE(reopened.worldInspection("district").session().terrainSnapshot(Destination));
        send(reopened,"redo","redo",2);
        CHECK(reopened.worldInspection("district").session().sourceRegion(Destination) == fixture.region);
        send(reopened,"deliver","commit",3);
    }
    REQUIRE(fs::remove(terrain));
    live::Workspace committed(fixture.options());
    CHECK(*RegionStore(committed.projectCache()).read(Destination) == fixture.region);
    CHECK(cacheFingerprint(fixture.source.root()) == original);
    const auto release = committed.run({{"op","export-plan"},{"session",committed.localEditorSession()}});
    REQUIRE(release.at("ok") == true);
    CHECK(release.at("plan").at("steps").at(0).at("recipe").at("commands").at(0) == command);
}

TEST_CASE("Region asset actions open and extend one shared world atomically",
          "[forge][asset-actions][staged-input][world-forge]") {
    const RegionFixture fixture;
    const auto encoded = RegionEncoder{}.encode(fixture.region);
    const auto terrain = fixture.state.path() / "source-terrain.bin";
    const auto locations = fixture.state.path() / "source-locations.bin";
    writeFile(terrain,encoded.terrain);
    auto missing = fixture.region;
    missing.locations.front().definitionId = 1;
    const auto missingLocations = RegionEncoder{}.encode(missing).locations;
    constexpr RegionId East = Destination + 0x100;
    constexpr RegionId Copy = East + 0x100;
    constexpr RegionId New = Copy + 0x100;
    {
        live::Workspace workspace(fixture.options());
        const auto session = workspace.localEditorSession();
        const auto act = [&](const std::string& action, const char* name, const char* operation, RegionId id, bool ok) {
            Json args{{"family","region"},{"id",id},{"project_revision",workspace.projectRevision()}};
            if (action == "import") args.update({{"terrain",terrain.string()},{"locations",locations.string()}});
            if (action == "copy") args["source"] = Destination;
            auto request = live::prepareAssetAction(action,name,std::move(args));
            CHECK(request.dump().find(terrain.string()) == std::string::npos);
            CHECK(request.dump().find(locations.string()) == std::string::npos);
            request["id"] = operation;
            request["session"] = session;
            const auto reply = workspace.run(request);
            INFO(reply.value("message",""));
            REQUIRE(reply.at("ok") == ok);
            return reply;
        };

        writeFile(locations,missingLocations);
        const auto start = workspace.projectRevision();
        act("import","district","bad-initial",Destination,false);
        CHECK_FALSE(workspace.worldRevision());
        CHECK(workspace.status().at("active_documents") == 0);
        CHECK(workspace.projectRevision() == start);

        writeFile(locations,encoded.locations);
        const auto opened = act("import","district","first",Destination,true);
        CHECK(opened.at("draft") == "district");
        CHECK(opened.at("revision") == 1);
        CHECK(workspace.worldInspection("district").session().sourceRegion(Destination) == fixture.region);

        const auto current = workspace.projectRevision();
        writeFile(locations,missingLocations);
        act("import","annex","bad-extension",East,false);
        REQUIRE(workspace.worldRevision());
        CHECK(workspace.worldRevision()->revision == 1);
        CHECK(workspace.projectRevision() == current);
        CHECK(workspace.worldInspection("district").session().target().regions == std::vector<RegionId>{Destination});

        writeFile(locations,encoded.locations);
        const auto expanded = act("import","annex","extension",East,true);
        CHECK(expanded.at("draft") == "district");
        CHECK(expanded.at("revision") == 2);
        CHECK(act("copy","clone","copy",Copy,true).at("revision") == 3);
        CHECK(act("new","blank","new",New,true).at("revision") == 4);
        CHECK(workspace.status().at("active_documents") == 1);
    }
    REQUIRE(fs::remove(terrain));
    REQUIRE(fs::remove(locations));
    live::Workspace reopened(fixture.options());
    const auto& session = reopened.worldInspection("district").session();
    // Native opcode zero derives height from the destination coordinates.
    // Import decodes at East. Copy preserves the resolved source heights.
    const auto imported = RegionDecoder{}.decode(East,encoded.terrain,encoded.locations);
    CHECK(imported.tiles != fixture.region.tiles);
    CHECK(session.sourceRegion(East) == imported);
    CHECK(session.sourceRegion(East).locations == fixture.region.locations);
    CHECK(session.sourceRegion(Destination) == fixture.region);
    auto copied = fixture.region;
    copied.id = Copy;
    CHECK(session.sourceRegion(Copy) == copied);
    CHECK(session.sourceRegion(New).locations.empty());

    auto request = live::prepareAssetAction("export","-",{{"family","region"},{"id",East}});
    request["session"] = reopened.localEditorSession();
    request["id"] = "export";
    const auto exported = reopened.run(request);
    REQUIRE(exported.at("ok") == true);
    const auto output = RegionEncoder{}.encode(session.sourceRegion(East));
    live::writeAssetExport(exported,terrain,locations);
    CHECK(StagedInput::load(terrain,"terrain").bytes == output.terrain);
    CHECK(StagedInput::load(locations,"locations").bytes == output.locations);
}

TEST_CASE("Independent map documents preserve unrelated pending regions and recover",
          "[forge][world-forge][asset-actions][map-documents]") {
    const RegionFixture fixture;
    const auto fingerprint = cacheFingerprint(fixture.source.root());
    constexpr RegionId Island = 0x2020;
    constexpr RegionId Annex = Island + 0x100;
    constexpr RegionId Other = 0x6060;
    std::string agent;
    {
        live::Workspace workspace(fixture.options());
        const auto editor = workspace.localEditorSession();
        agent = workspace.run({{"op","join"},{"agent","codex"}}).at("session").get<std::string>();
        auto create = [&](const char* name, const char* op, RegionId id, const std::string& session,
                          bool scoped, bool success, std::optional<std::uint64_t> revision = {}) {
            Json args{{"family","region"},{"id",id},{"project_revision",workspace.projectRevision()}};
            if (scoped) args["document"] = true;
            if (revision) args["revision"] = *revision;
            auto reply = workspace.run({{"op","asset"},{"action","new"},{"draft",name},{"id",op},
                                        {"session",session},{"arguments",args}});
            INFO(reply.dump());
            REQUIRE(reply.at("ok") == success);
            return reply;
        };
        create("world","old",Destination,editor,false,true);
        const auto pending = workspace.status().at("drafts").at("world");
        const auto island = create("island","new-island",Island,agent,true,true);
        CHECK(island.at("owner") == "codex");
        CHECK(island.at("independent_world") == true);
        CHECK(island.at("document_id") != pending.at("document_id"));
        CHECK(workspace.worldRevision()->name == "world");
        CHECK(workspace.worldRevision(Island)->name == "island");
        const auto ask = workspace.run({{"op","request_handoff"},{"session",agent},
            {"draft","world"},{"revision",pending.at("revision")},{"generation",pending.at("generation")}});
        REQUIRE(ask.at("ok") == true);
        CHECK(workspace.status().at("handoff_requests").size() == 1);
        CHECK(workspace.status().at("drafts").at("world").at("owner") == "elforge-operator");
        const auto staleRequest = workspace.run({{"op","request_handoff"},{"session",agent},
            {"draft","world"},{"revision",99u},{"generation",0u}});
        CHECK(staleRequest.at("ok") == false);

        create("duplicate","claimed",Island,editor,true,false);
        create("duplicate","legacy-claim",Destination,agent,true,false);
        auto attempt = workspace.run({{"op","open"},{"id","claim-overlap"},{"session",agent},
            {"draft","overlap"},{"document",true},{"target",{{"type","world"},{"regions",{Island,Destination}}}}});
        CHECK(attempt.at("ok") == false);
        const auto annex = create("island","annex",Annex,agent,true,true,1);
        CHECK(annex.at("draft") == "island");
        CHECK(annex.at("revision") == 2);
        CHECK(workspace.worldRevision(Annex)->name == "island");
        create("other","other",Other,editor,true,true);
        REQUIRE(workspace.run({{"op","request_handoff"},{"session",agent},{"draft","other"},
                               {"revision",1u},{"generation",0u}}).at("ok") == true);
        CHECK(workspace.status().at("handoff_requests").at(0).at("draft") == "other");
        REQUIRE(workspace.run({{"op","take_over"},{"id","approve"},{"session",editor},{"draft","other"},
                               {"revision",1u},{"generation",0u},{"assignee","codex"}}).at("ok") == true);
        CHECK(workspace.status().at("handoff_requests").empty());
        REQUIRE(workspace.run({{"op","take_over"},{"id","return"},{"session",agent},{"draft","other"},
                               {"revision",2u},{"generation",1u},{"assignee","elforge-operator"}}).at("ok") == true);

        CHECK(workspace.projectView().diagnostics.empty());
        CHECK(RegionStore(*workspace.projectView().cache).contains(Island));
        CHECK(RegionStore(*workspace.projectView().cache).contains(Destination));
        const auto commit = workspace.run({{"op","deliver"},{"id","commit-island"},{"session",agent},
                                            {"draft","island"},{"revision",2u}});
        INFO(commit.dump());
        REQUIRE(commit.at("ok") == true);
        CHECK(RegionStore(workspace.projectCache()).contains(Island));
        CHECK(RegionStore(workspace.projectCache()).contains(Annex));
        CHECK_FALSE(RegionStore(workspace.projectCache()).contains(Destination));
        CHECK_FALSE(RegionStore(workspace.projectCache()).contains(Other));
        CHECK(workspace.status().at("drafts").at("world").at("revision") == pending.at("revision"));
        CHECK(workspace.status().at("drafts").at("world").at("owner") == "elforge-operator");
        CHECK(workspace.status().at("drafts").at("island").at("document_dirty") == false);
        CHECK(workspace.status().at("drafts").at("other").at("document_dirty") == true);
        const auto drop = workspace.run({{"op","abandon_document"},{"id","close-other"},{"session",editor},
                                         {"draft","other"},{"revision",3u}});
        REQUIRE(drop.at("ok") == true);
        CHECK_FALSE(workspace.worldRevision(Other));
        CHECK_FALSE(RegionStore(*workspace.projectView().cache).contains(Other));
    }
    live::Workspace recovered(fixture.options());
    CHECK(recovered.worldRevision(Island)->name == "island");
    CHECK(recovered.worldRevision(Annex)->name == "island");
    CHECK(recovered.worldRevision(Destination)->name == "world");
    CHECK_FALSE(recovered.worldRevision(Other));
    CHECK(RegionStore(recovered.projectCache()).contains(Island));
    CHECK_FALSE(RegionStore(recovered.projectCache()).contains(Destination));
    CHECK(RegionStore(*recovered.projectView().cache).contains(Destination));
    CHECK(cacheFingerprint(fixture.source.root()) == fingerprint);

    // The committed map may close without making later compensation impossible.
    const auto closed = recovered.run({{"op","abandon_document"},{"id","close-island"},{"session",agent},
        {"draft","island"},{"revision",3u}});
    REQUIRE(closed.at("ok") == true);
    const auto reversed = recovered.run({{"op","compensate"},{"id","compensate-island"},{"session",agent},
        {"commit_revision",1u}});
    INFO(reversed.dump());
    REQUIRE(reversed.at("ok") == true);
    CHECK_FALSE(RegionStore(recovered.projectCache()).contains(Island));
    CHECK(RegionStore(*recovered.projectView().cache).contains(Destination));
    CHECK(cacheFingerprint(fixture.source.root()) == fingerprint);
}

TEST_CASE("Copying a region into an independent map does not claim the source",
          "[forge][world-forge][asset-actions][map-documents]") {
    const RegionFixture fixture;
    constexpr RegionId Copy = 0x3030;
    live::Workspace workspace(fixture.options());
    const auto editor = workspace.localEditorSession();
    const auto agent = workspace.run({{"op","join"},{"agent","codex"}}).at("session").get<std::string>();
    const auto payload = RegionEncoder{}.encode(fixture.region);
    REQUIRE(workspace.run({{"op","asset"},{"action","import"},{"draft","world"},{"id","old"},
        {"session",editor},{"arguments",{{"family","region"},{"id",Destination},
            {"terrain",StagedInput{"terrain",payload.terrain}.describe()},
            {"locations",StagedInput{"locations",payload.locations}.describe()}}}}).at("ok") == true);
    const auto copy = workspace.run({{"op","asset"},{"action","copy"},{"draft","copy"},{"id","copy"},
        {"session",agent},{"arguments",{{"family","region"},{"id",Copy},{"source",Destination},
                                       {"document",true}}}});
    INFO(copy.dump());
    REQUIRE(copy.at("ok") == true);
    CHECK(copy.at("target").at("regions") == Json::array({Copy}));
    CHECK(workspace.worldRevision(Destination)->name == "world");
    const auto& session = workspace.worldInspection("copy").session();
    auto expected = fixture.region;
    expected.id = Copy;
    CHECK(session.sourceRegion(Copy) == expected);
    REQUIRE(workspace.run({{"op","save_document"},{"id","save"},{"session",agent},
        {"draft","copy"},{"revision",1u}}).at("ok") == true);
    REQUIRE(workspace.run({{"op","undo"},{"id","undo"},{"session",agent},
        {"draft","copy"},{"revision",2u}}).at("ok") == true);
    CHECK_FALSE(RegionStore(*workspace.projectView().cache).contains(Copy));
    REQUIRE(workspace.run({{"op","discard_document"},{"id","restore"},{"session",agent},
        {"draft","copy"},{"revision",3u}}).at("ok") == true);
    CHECK(RegionStore(*workspace.projectView().cache).contains(Copy));
    REQUIRE(workspace.run({{"op","deliver"},{"id","commit-copy"},{"session",agent},
        {"draft","copy"},{"revision",4u}}).at("ok") == true);
    CHECK(*RegionStore(workspace.projectCache()).read(Copy) == expected);
    CHECK_FALSE(RegionStore(workspace.projectCache()).contains(Destination));
    const auto deny = workspace.run({{"op","abandon_document"},{"id","deny-release"},{"session",editor},
        {"draft","world"},{"revision",1u}});
    CHECK(deny.at("ok") == false);
    REQUIRE(workspace.run({{"op","deliver"},{"id","commit-legacy"},{"session",editor},
        {"draft","world"},{"revision",1u}}).at("ok") == true);
    REQUIRE(workspace.run({{"op","abandon_document"},{"id","release"},{"session",editor},
        {"draft","world"},{"revision",2u}}).at("ok") == true);
    CHECK_FALSE(workspace.worldRevision());
    CHECK_FALSE(workspace.worldRevision(Destination));
    CHECK(RegionStore(workspace.projectCache()).contains(Destination));
    REQUIRE(workspace.run({{"op","open"},{"id","open-released"},{"session",agent},{"draft","reopened"},
        {"document",true},{"target",{{"type","world"},{"regions",{Destination}}}}}).at("ok") == true);
    CHECK(workspace.worldRevision(Destination)->name == "reopened");
}
