#include "DiagnosticsCommands.h"

#include <algorithm>
#include <charconv>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string_view>

#include "diagnostics/Analysis.h"
#include "diagnostics/Export.h"
#include "live/LiveConnection.h"

namespace {
using namespace eld::forge;
using nlohmann::json;

[[noreturn]] void usage() {
    throw std::invalid_argument(
        "Usage: forge diagnostics status|summary|report|timeline|agent NAME|errors|performance|export DIRECTORY "
        "[--state DIRECTORY | --directory DIRECTORY | --socket PATH] [--json] "
        "[--session ID] [--agent NAME] [--operation ID_OR_NAME] [--target DRAFT] [--category NAME] "
        "[--source NAME] [--since-ms UTC_EPOCH_MS] [--until-ms UTC_EPOCH_MS] [--status STATUS] [--error] "
        "[--thresholds FILE] [--limit COUNT] [--screenshot OPERATION_ID PNG] [--recipe FILE]");
}

template<class Number>
Number number(std::string_view text) {
    Number value{};
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc{} || end != text.data() + text.size()) usage();
    return value;
}

void printEvents(const std::vector<json>& events, bool machine, std::size_t limit) {
    if (machine) std::cout << "[\n";
    const auto first = events.size() > limit ? events.size() - limit : 0;
    for (std::size_t i = first; i < events.size(); ++i) {
        const auto& event = events[i];
        if (machine) {
            if (i != first) std::cout << ",\n";
            std::cout << event.dump();
            continue;
        }
        std::cout << event.at("timestamp_ms") << ' ' << event.value("kind","") << ' ' << event.value("status","")
            << ' ' << event.value("agent",event.value("source","")) << ' ' << event.value("command","")
            << ' ' << event.value("target","") << ' ' << event.at("operation_id").get<std::string>();
        if (event.contains("duration_us")) std::cout << ' ' << event["duration_us"] << " µs";
        if (event.contains("error")) std::cout << ' ' << event["error"].at("message").get<std::string>();
        std::cout << '\n';
    }
    if (machine) std::cout << "\n]\n";
}

}

int runDiagnosticsCommands(std::span<char*> arguments) {
    if (arguments.empty()) usage();
    const std::string_view action = arguments.front();
    arguments = arguments.subspan(1);
    diagnostics::Filter filter;
    diagnostics::ExportOptions output;
    diagnostics::Thresholds thresholds;
    auto socket = liveSocketPath();
    auto directory = diagnostics::standaloneDiagnosticsDirectory();
    bool machine = false;
    std::size_t limit = 200;
    if (action == "agent" || action == "export") {
        if (arguments.empty()) usage();
        if (action == "agent") filter.agent = arguments.front();
        else output.directory = arguments.front();
        arguments = arguments.subspan(1);
    } else if (action != "status" && action != "summary" && action != "report" &&
               action != "timeline" && action != "errors" && action != "performance") usage();
    for (std::size_t i = 0; i < arguments.size(); ++i) {
        const std::string_view flag(arguments[i]);
        const auto arg = [&] {
            if (++i == arguments.size()) usage();
            return arguments[i];
        };
        if (flag == "--json") machine = true;
        else if (flag == "--error") filter.status = "error";
        else if (flag == "--state") directory = std::filesystem::path(arg()) / "diagnostics";
        else if (flag == "--directory") directory = arg();
        else if (flag == "--socket") { socket = arg(); directory.clear(); }
        else if (flag == "--session") filter.session = arg();
        else if (flag == "--agent") filter.agent = arg();
        else if (flag == "--operation") filter.operation = arg();
        else if (flag == "--target") filter.target = arg();
        else if (flag == "--category") filter.category = arg();
        else if (flag == "--source") filter.source = arg();
        else if (flag == "--status") filter.status = arg();
        else if (flag == "--since-ms") filter.sinceMs = number<std::int64_t>(arg());
        else if (flag == "--until-ms") filter.untilMs = number<std::int64_t>(arg());
        else if (flag == "--limit") limit = number<std::size_t>(arg());
        else if (flag == "--recipe" && action == "export") output.recipes.emplace_back(arg());
        else if (flag == "--screenshot" && action == "export") {
            const std::string operation = arg();
            output.screenshots.push_back({arg(),operation});
        } else if (flag == "--thresholds") {
            std::ifstream input(arg(),std::ios::binary | std::ios::ate);
            const auto size = input.tellg();
            if (size < 0 || size > 8192) throw std::invalid_argument("Invalid diagnostic thresholds file");
            input.seekg(0);
            thresholds = diagnostics::Thresholds::read(json::parse(input));
        } else usage();
    }
    auto connection = json::object();
    auto retention = diagnostics::Retention::fromEnvironment();
    if (directory.empty()) {
        connection = LiveConnection(socket,std::chrono::seconds(2)).request({{"op","diagnostics-location"}}).document;
        if (!connection.value("enabled",false)) {
            if (action != "status") throw std::runtime_error("Live Forge diagnostics is unavailable");
            if (machine) std::cout << "{\"enabled\":false}\n";
            else std::cout << "Live Forge diagnostics is unavailable\n";
            return 0;
        }
        directory = connection.at("directory").get<std::string>();
        retention.hours = connection.value("retention_hours",retention.hours);
    }
    const auto snapshot = diagnostics::EventStore::read(directory,retention);
    if (action == "status") {
        const json status{{"enabled",true},{"session",snapshot.session},{"events",snapshot.events.size()},
            {"segments",snapshot.files},{"bytes",snapshot.bytes},{"skipped_records",snapshot.skippedRecords},
            {"expired_records",snapshot.expiredRecords},{"producer_dropped",connection.value("dropped",json(nullptr))}};
        if (machine) std::cout << status.dump(2) << '\n';
        else std::cout << "Session " << snapshot.session << " | " << snapshot.events.size() << " events | "
                       << snapshot.bytes << " bytes | " << snapshot.skippedRecords << " skipped records\n";
        return 0;
    }
    if (action == "errors") filter.status = "error";
    const auto events = diagnostics::filterEvents(snapshot,filter);
    if (action == "timeline" || action == "errors") {
        printEvents(events,machine,limit);
        return 0;
    }
    const auto report = diagnostics::analyze(events,thresholds);
    if (action == "export") {
        diagnostics::exportDiagnostics(snapshot,events,report,output);
        if (machine) std::cout << json{{"export",output.directory.string()},{"events",events.size()}}.dump() << '\n';
        else std::cout << "Exported " << events.size() << " events to " << output.directory << '\n';
    } else if (machine) {
        if (action == "performance") std::cout << report.at("performance").dump(2) << '\n';
        else std::cout << report.dump(2) << '\n';
    } else if (action == "summary") {
        std::cout << snapshot.session << " | " << report.at("operations") << " operations | "
                  << report.at("failed_operations") << " failures | " << report.at("agents").size() << " agents | "
                  << report.at("findings").size() << " findings\n";
    } else if (action == "performance") {
        for (const auto& [name, sample] : report.at("performance").at("stages").items()) {
            std::cout << name << " | " << sample.at("count") << " calls | " << sample.at("total_us")
                << " µs total | " << sample.at("max_us") << " µs maximum\n";
        }
    } else std::cout << diagnostics::renderReport(report);
    return 0;
}
