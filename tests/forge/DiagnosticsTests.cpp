#include <algorithm>
#include <atomic>
#include <filesystem>
#include <fstream>
#include <thread>

#include <catch2/catch_test_macros.hpp>

#include "diagnostics/Analysis.h"
#include "diagnostics/Export.h"
#include "diagnostics/Privacy.h"
#include "diagnostics/Telemetry.h"

namespace {
using namespace eld::forge::diagnostics;
using nlohmann::json;
namespace fs = std::filesystem;

class Temporary {
public:
    Temporary() : path(fs::temp_directory_path() / ("eldoria-diagnostics-" + randomId())) {
        fs::create_directory(path);
        fs::permissions(path,fs::perms::owner_all,fs::perm_options::replace);
    }
    ~Temporary() { std::error_code ignored; fs::remove_all(path,ignored); }
    fs::path path;
};

void command(Telemetry& telemetry, std::string_view agent, unsigned revision, bool ok) {
    const auto id = telemetry.identify();
    Operation event(telemetry,id,Source::Unattributed,
        {{"op","apply"},{"draft","camp"},{"revision",revision},{"id","test-1"},
         {"session","00112233445566778899aabbccddeeff0011223344556677"},
         {"commands",json::array({{{"type","raise"},{"strength",0.25},{"secret","private-data"}}})}});
    event.started();
    Operation::agent(agent);
    Operation::draft({{"type","world"},{"regions",{12850}}},revision,revision);
    {
        const Scope stage(Stage::Terrain);
    }
    if (ok) event.finish({{"ok",true},{"revision",revision+1},{"changed_regions",{12850}}});
    else event.finish({{"ok",false},{"category","conflict"},{"message","Forge draft revision changed"},
                       {"actual_revision",revision+1}});
}

}

TEST_CASE("Forge diagnostic operations correlate queue phases and isolate agents", "[unit][forge][diagnostics]") {
    const Temporary directory;
    Telemetry telemetry(directory.path);
    REQUIRE(telemetry.store() != nullptr);
    std::vector<std::jthread> agents;
    for (unsigned i = 0; i < 4; ++i) {
        agents.emplace_back([&,i] {
            for (unsigned revision = 0; revision < 12; ++revision) {
                command(telemetry,"agent-" + std::to_string(i),revision,revision % 2 == 0);
            }
        });
    }
    agents.clear();
    const auto id = telemetry.identify();
    const json request{{"op","inspect"},{"draft","camp"},{"query","validate"}};
    {
        Operation queued(telemetry,id,Source::Unattributed,request);
        queued.queue("queued",7,1);
        queued.defer();
    }
    {
        Operation worker(telemetry,id,Source::Unattributed,request);
        worker.queue("running",7,0);
        Operation::agent("agent-0");
        worker.finish({{"ok",true},{"result",{{"valid",false}}}});
    }
    telemetry.store()->flush();
    const auto snapshot = EventStore::read(directory.path);
    REQUIRE(snapshot.events.size() == 51);
    REQUIRE(telemetry.store()->dropped() == 0);
    const auto correlated = filterEvents(snapshot,{.agent="agent-0",.operation=id.operation});
    REQUIRE(correlated.size() == 3);
    for (const auto& row : correlated) {
        CHECK(row.at("correlation_id") == id.correlation);
        CHECK(row.at("job") == 7);
    }
    CHECK(correlated.back().at("status") == "error");
    CHECK(correlated.back().at("error").at("category") == "validation");
    const auto report = analyze(snapshot.events);
    CHECK(report.at("agents").size() == 4);
    CHECK(report.at("commands").at("raise") == 24);
    CHECK(report.at("rejected_commands").at("raise") == 24);
    CHECK(report.at("errors").at("conflict") == 24);
    CHECK(report.at("performance").at("stages").at("terrain").at("count") == 48);
    CHECK(json(snapshot.events).dump().find("private-data") == std::string::npos);
}

TEST_CASE("Forge diagnostics bounds segments and recovers an interrupted record", "[unit][forge][diagnostics]") {
    const Temporary directory;
    const Retention retention{1024,2,1};
    std::string session;
    {
        EventStore store(directory.path,retention);
        session = store.session();
        for (unsigned n = 0; n < 20; ++n) {
            store.submit({{"format",EventFormat},{"version",EventVersion},{"session",session},{"kind","operation"},
                {"source","service"},{"category","service"},{"timestamp_ms",timestampMs()},
                {"operation_id",std::to_string(n)},{"status","ok"},{"payload",std::string(260,'x')}});
        }
        store.flush();
        REQUIRE(store.dropped() == 0);
    }
    auto snapshot = EventStore::read(directory.path,retention);
    CHECK(snapshot.files == 2);
    CHECK(snapshot.bytes <= 2048);
    CHECK(snapshot.events.size() < 20);
    fs::path last;
    unsigned index = 0;
    for (const auto& entry : fs::directory_iterator(directory.path)) {
        const auto name = entry.path().filename().string();
        if (!name.starts_with("events-")) continue;
        const auto current = std::stoul(name.substr(7));
        if (current >= index) { index = current; last = entry.path(); }
    }
    REQUIRE(!last.empty());
    std::ofstream(last,std::ios::app) << "{\"interrupted\":";
    CHECK(EventStore::read(directory.path,retention).skippedRecords == 1);
    {
        EventStore store(directory.path,retention);
        CHECK(store.session() == session);
        store.submit({{"format",EventFormat},{"version",EventVersion},{"session",session},{"kind","operation"},
            {"source","service"},{"category","service"},{"timestamp_ms",timestampMs()},
            {"operation_id","recovered"},{"status","ok"}});
        store.flush();
    }
    snapshot = EventStore::read(directory.path,retention);
    CHECK(snapshot.skippedRecords == 0);
    CHECK(snapshot.events.back().at("operation_id") == "recovered");
    for (const auto& entry : fs::directory_iterator(directory.path)) {
        if (entry.path().extension() == ".jsonl") {
            fs::last_write_time(entry.path(),fs::file_time_type::clock::now()-std::chrono::hours(2));
        }
    }
    CHECK(EventStore::read(directory.path,retention).events.empty());
}

TEST_CASE("Forge diagnostic exports contain only the diagnostic schema", "[unit][forge][diagnostics]") {
    const Temporary directory;
    Telemetry telemetry(directory.path);
    REQUIRE(telemetry.store() != nullptr);
    const std::string secret = "never-share-this-credential$!";
    {
        Operation query(telemetry,telemetry.identify(),Source::Unattributed,
            {{"op","inspect"},{"query","tile"},{"session",secret},{"draft","camp"},{"arguments",{{"x",3237},
            {"y",3232},{"message",secret},{"path",secret},{"token",secret}}}});
        Operation::agent("builder");
        query.failure("recipe",secret);
    }
    const auto recipe = directory.path / "private.json";
    std::ofstream(recipe) << json{{"format","eldoria.forge"},{"version",1},{"target",{{"type","new_model"},{"file",secret}}},
        {"commands",json::array({{{"type","primitive"},{"kind","cube"},{"name",secret},{"size",{4,4,4}}}})}}.dump();
    telemetry.store()->flush();
    const auto snapshot = EventStore::read(directory.path);
    const auto output = directory.path / "share";
    exportDiagnostics(snapshot,snapshot.events,analyze(snapshot.events),{.directory=output,.recipes={recipe}});
    for (const auto& file : fs::directory_iterator(output)) {
        std::ifstream stream(file.path());
        const std::string data{std::istreambuf_iterator<char>(stream),std::istreambuf_iterator<char>{}};
        CHECK(data.find(secret) == std::string::npos);
        CHECK(data.find("journal.jsonl") == std::string::npos);
    }
    std::ifstream manifestStream(output / "manifest.json");
    const auto manifest = json::parse(manifestStream);
    CHECK(manifest.at("version") == 1);
    CHECK(manifest.at("events") == 1);
    CHECK(manifest.at("recipes").size() == 1);
    CHECK(snapshot.events.front().at("parameters").at("arguments").at("x") == 3237);
    CHECK(snapshot.events.front().at("error").at("message") == "Forge recipe failed");
    CHECK_THROWS(exportDiagnostics(snapshot,snapshot.events,analyze(snapshot.events),{.directory=output}));
}

TEST_CASE("Analysis separates observer work and uses configurable thresholds", "[unit][forge][diagnostics]") {
    const Temporary directory;
    Telemetry telemetry(directory.path);
    REQUIRE(telemetry.store() != nullptr);
    for (unsigned i = 0; i < 5; ++i) {
        for (const auto source : {Source::Unattributed,Source::Observer}) {
            const json request{{"op","inspect"},{"draft","camp"},{"query","tile"},{"arguments",{{"x",10},{"y",20}}}};
            Operation event(telemetry,telemetry.identify(),source,request);
            if (source != Source::Observer) Operation::agent("builder");
            Operation::draft({{"type","world"}},2,2);
            event.finish({{"ok",true},{"revision",2}});
        }
    }
    telemetry.store()->flush();
    const auto snapshot = EventStore::read(directory.path);
    auto thresholds = Thresholds::read(json::parse(R"({"repeated_queries":5,"expensive_us":0})"));
    auto report = analyze(snapshot.events,thresholds);
    CHECK(report.at("by_source").at("observer") == 5);
    CHECK(report.at("agents").at("builder").at("inspections") == 5);
    REQUIRE(report.at("findings").size() == 1);
    CHECK(report.at("findings").front().at("measured") == 5);
    thresholds.repeatedQueries = 6;
    CHECK(analyze(snapshot.events,thresholds).at("findings").empty());
}
