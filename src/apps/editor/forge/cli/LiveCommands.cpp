#include "LiveCommands.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <limits>
#include <optional>
#include <random>
#include <thread>
#include <utility>
#include <vector>

#include "QueryArguments.h"
#include "live/AssetActions.h"
#include "live/LiveConnection.h"
#include "live/LiveService.h"
#include "session/Validation.h"

namespace {
using nlohmann::json;
using namespace eld::forge;
using namespace std::chrono_literals;

[[noreturn]] void usage() {
    throw ForgeError(ErrorKind::Recipe,
        "Usage: forge live [--socket PATH] [--id ID] [--async] [--generation N] "
        "serve CACHE STATE WORLD_BUILDER [PROJECT] | join AGENT [--token-only] | status [--compact [draft=NAME]] | leave | events CURSOR | "
        "playtest ACTION [key=JSON...] | playtest capture --png FILE tab=N | playtest wait tab=N after=TICK [timeout_ms=N] | "
        "gameplay ACTION world=NAME profile=NAME [key=JSON] | project asset|list|uses|binary [key=JSON] | project npc [--png FILE] id=N [key=JSON] | "
        "asset new|copy|import DRAFT family=NAME [key=JSON] | "
        "asset export DRAFT|- family=NAME output=PATH [locations_output=PATH] [key=JSON] | "
        "npc_model DRAFT id=N part=body|head slot=N model=N project_revision=N [scope=private|shared] [key=JSON] | "
        "open DRAFT TARGET [key=JSON] | apply DRAFT REVISION COMMAND [key=JSON] | batch DRAFT REVISION FILE | "
        "take_over DRAFT REVISION GENERATION [assignee=NAME] [region=ID] | request_handoff DRAFT REVISION GENERATION | "
        "reset_definition DRAFT REVISION [fields=ARRAY] [basis=draft|source] | undo DRAFT REVISION | redo DRAFT REVISION | save_document DRAFT REVISION | discard_document DRAFT REVISION | abandon_document DRAFT REVISION | history_policy DRAFT REVISION policy=JSON | expand_world DRAFT REVISION regions=JSON | reservations DRAFT REVISION enabled=JSON | reserve_region DRAFT REVISION region=JSON assignee=JSON | inspect DRAFT [QUERY [key=JSON]] | deliver DRAFT REVISION [key=JSON] | capture DRAFT PNG [key=JSON] | "
        "stream | preview_set COMMIT_REVISION MEMBERS_FILE | preview_clear ID | commit_set COMMIT_REVISION MEMBERS_FILE [--compact] | compensate COMMIT_REVISION | prepare_release COMMIT_REVISION | "
        "pick DRAFT X Y [key=JSON] | wait OPERATION [PNG] | export DRAFT RECIPE [--symbolic] | export-plan PLAN | annotate KIND CODE [TARGET]");
}

json readJson(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    const auto length = input.tellg();
    if (length < 0 || length > 8 * 1024 * 1024) throw ForgeError(ErrorKind::Recipe,"Invalid Forge JSON input size");
    std::string bytes(static_cast<std::size_t>(length), '\0');
    if (!input.seekg(0) || !input.read(bytes.data(), length)) throw ForgeError(ErrorKind::Recipe,"Cannot read Forge JSON input");
    auto parsed = json::parse(bytes);
    return parsed;
}

json fields(std::span<char*> arguments) {
    auto result = json::object();
    for (const std::string_view argument : arguments) {
        if (argument.starts_with('@')) {
            const auto values = readJson(std::string(argument.substr(1)));
            if (!values.is_object()) usage();
            for (const auto& [key, value] : values.items()) {
                if (result.contains(key)) usage();
                result[key] = value;
            }
            continue;
        }
        const auto delimiter = argument.find('=');
        if (delimiter == 0 || delimiter == std::string_view::npos) usage();
        const std::string key(argument.substr(0,delimiter));
        if (result.contains(key)) usage();
        const auto value = argument.substr(delimiter + 1);
        auto parsed = json::parse(value, nullptr, false);
        if (parsed.is_discarded()) result[key] = value;
        else result[key] = std::move(parsed);
    }
    return result;
}

std::filesystem::path takeOutput(json& values, const char* key) {
    if (!values.contains(key) || !values.at(key).is_string()) usage();
    const auto path = values.at(key).get<std::string>();
    if (path.empty() || path.find('\0') != std::string::npos) usage();
    values.erase(key);
    return path;
}

std::string requestId() {
    const auto now = std::chrono::steady_clock::now().time_since_epoch().count();
    return std::to_string(now) + "-" + std::to_string(std::random_device{}());
}

// Waiting is a client-side convenience. Never block the editor thread while
// the server produces another authoritative snapshot.
LiveReply waitForPlaytest(const std::filesystem::path& socket, const json& request) {
    if (!request.contains("tab") || !request.at("tab").is_number_unsigned() ||
        !request.contains("after") || !request.at("after").is_number_unsigned() ||
        (request.contains("timeout_ms") && !request.at("timeout_ms").is_number_unsigned())) usage();
    const auto timeout = request.value("timeout_ms",std::uint64_t{5000});
    if (timeout < 50 || timeout > 30000)
        throw ForgeError(ErrorKind::Recipe,"playtest wait timeout_ms must be 50 to 30000");
    const auto after = request.at("after").get<std::uint64_t>();
    const json poll{{"op","playtest"},{"session",request.at("session")},{"action","events"},
                    {"tab",request.at("tab")},{"since",after}};
    using Clock = std::chrono::steady_clock;
    const auto budget = std::chrono::milliseconds(timeout);
    const auto deadline = Clock::now() + budget;
    LiveConnection connection(socket, budget);
    for (;;) {
        auto reply = connection.request(poll);
        auto& result = reply.document;
        if (!result.value("ok",false)) return reply;
        if (result.at("paused").get<bool>()) {
            result.update({{"ok",false},{"category","conflict"},{"message","Playtest is paused"}});
            return reply;
        }
        if (result.at("tick").get<std::uint64_t>() > after) return reply;
        std::this_thread::sleep_until(std::min(deadline,Clock::now()+100ms));
        if (Clock::now() >= deadline) {
            result.update({{"ok",false},{"category","timeout"},{"message","Playtest tick did not advance before the deadline"}});
            return reply;
        }
    }
}

template<class Bytes>
void writeFile(const std::filesystem::path& path, const Bytes& bytes) {
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    file.close();
    if (!file) throw ForgeError(ErrorKind::Operation,"Cannot write " + path.string());
}

}

static int runOne(std::span<char*> arguments, LiveConnection* persistent = nullptr) {
    auto socket = liveSocketPath();
    std::string id;
    bool asynchronous = false;
    std::optional<std::uint64_t> generation;
    while (!arguments.empty() && std::string_view(arguments.front()).starts_with("--")) {
        const std::string_view flag(arguments.front());
        if (persistent && (flag == "--socket" || flag == "--async")) usage();
        if (flag == "--async") {
            asynchronous = true;
            arguments = arguments.subspan(1);
        } else if (flag == "--generation" && !generation && arguments.size() > 1) {
            generation = queryNumber<std::uint64_t>(arguments[1]);
            arguments = arguments.subspan(2);
        } else if ((flag == "--socket" || flag == "--id") && arguments.size() > 1) {
            if (flag == "--socket") socket = arguments[1];
            else id = arguments[1];
            arguments = arguments.subspan(2);
        } else usage();
    }
    if (arguments.empty()) usage();
    const std::string_view action(arguments.front());
    arguments = arguments.subspan(1);
    if (persistent && (action == "serve" || action == "stream" || action == "join")) usage();
    if (action == "stream") {
        if (!arguments.empty() || asynchronous || generation || !id.empty()) usage();
        LiveConnection connection(socket);
        std::string line;
        while (std::getline(std::cin,line)) {
            try {
                if (line.size() > 4194304) usage();
                auto parts = json::parse(line).get<std::vector<std::string>>();
                if (parts.empty() || parts.size() > 1024) usage();
                std::vector<char*> args;
                for (auto& part : parts) {
                    if (part.find('\0') != std::string::npos) usage();
                    args.push_back(part.data());
                }
                runOne(args,&connection);
            } catch (const std::exception& issue) {
                // Never retry a write after a lost reply. One answer per line.
                std::cout << json{{"ok",false},{"category","client"},{"message",issue.what()}}
                    .dump(-1,' ',false,json::error_handler_t::replace) << '\n';
            }
            if (!std::cout.flush()) return 1;
        }
        return 0;
    }
    if (action == "serve") {
        if (generation) usage();
        if (arguments.size() != 3 && arguments.size() != 4) usage();
        const auto project = arguments.size() == 4 ? std::filesystem::canonical(arguments[3]) : std::filesystem::path{};
        serveLiveForge({std::filesystem::canonical(arguments[0]), std::filesystem::absolute(arguments[1]),
                        std::filesystem::absolute(socket), arguments[2], project});
        return 0;
    }
    const bool compact = (action == "commit_set" || action == "deliver") && !arguments.empty() &&
                         std::string_view(arguments.back()) == "--compact";
    if (compact) arguments = arguments.first(arguments.size()-1);
    json request{{"op",action}};
    if (const char* session = std::getenv("ELDORIA_FORGE_SESSION"); session && *session) request["session"] = session;
    auto args = [&](std::size_t index) -> std::string_view { return arguments[index]; };
    auto require = [&](std::size_t count) { if (arguments.size() != count) usage(); };
    std::filesystem::path output, locationsOutput;
    bool tokenOnly = false;
    if (action == "join") {
        if (arguments.size() == 2 && args(1) == "--token-only") tokenOnly = true;
        else require(1);
        request["agent"] = args(0);
    } else if (action == "playtest") {
        if (arguments.empty() || generation || asynchronous) usage();
        if (!request.contains("session"))
            throw ForgeError(ErrorKind::Conflict,"Set ELDORIA_FORGE_SESSION after joining the workspace");
        const auto command = args(0);
        request["action"] = command;
        auto options = arguments.subspan(1);
        if (command == "capture") {
            if (options.size() < 3 || std::string_view(options[0]) != "--png")
                throw ForgeError(ErrorKind::Recipe,"Use forge live playtest capture --png FILE tab=N");
            output = options[1];
            if (output.empty()) usage();
            options = options.subspan(2);
        }
        const auto values = fields(options);
        for (const auto& [key,value] : values.items()) {
            // The desktop validates the field set for each action. Keep
            // command identity, authority and output paths under CLI control.
            if (request.contains(key) || key == "id" || key == "agent" || key == "client" ||
                key == "output" || key == "path") usage();
            if (command == "wait" && key != "tab" && key != "after" && key != "timeout_ms") usage();
            request[key] = value;
        }
        if (command != "list" && command != "inspect" && command != "events" &&
            command != "capture" && command != "wait")
            request["id"] = id.empty() ? requestId() : id;
        else if (!id.empty()) usage();
    } else if (action == "gameplay") {
        if (arguments.empty() || generation) usage();
        request["action"] = args(0);
        const auto values = fields(arguments.subspan(1));
        for (const auto& [key,value] : values.items()) {
            if (key != "world" && key != "profile" && key != "revision" && key != "commands" && key != "assignee") usage();
            request[key] = value;
        }
        if (args(0) != "inspect" && args(0) != "profiles") request["id"] = id.empty() ? requestId() : id;
    } else if (action == "project") {
        if (arguments.empty()) usage();
        request["query"] = args(0);
        auto options = arguments.subspan(1);
        // The path belongs to the local CLI. The service only receives a
        // request for a PNG attachment alongside the inspected pose.
        if (args(0) == "npc" && options.size() >= 2) {
            if (std::string_view(options.front()) == "--png") {
                output = options[1];
                if (output.empty()) usage();
                options = options.subspan(2);
            } else if (std::string_view(options[options.size()-2]) == "--png") {
                output = options.back();
                if (output.empty()) usage();
                options = options.first(options.size()-2);
            }
        }
        auto values = fields(options);
        if (args(0) == "npc") {
            if (!output.empty()) {
                if (values.contains("preview") && values.at("preview") != true) usage();
                values["preview"] = true;
            } else if (values.contains("preview") && values.at("preview") == true) {
                throw ForgeError(ErrorKind::Recipe,"Use project npc --png FILE to save the preview");
            }
        }
        request["arguments"] = std::move(values);
    } else if (action == "asset") {
        if (arguments.size() < 3) usage();
        if (!request.contains("session"))
            throw ForgeError(ErrorKind::Conflict,"Set ELDORIA_FORGE_SESSION after joining the workspace");
        auto values = fields(arguments.subspan(2));
        if (args(0) == "export") {
            if (asynchronous || generation || values.contains("source_draft")) usage();
            // Export destinations belong to this client and never enter the request.
            output = takeOutput(values,"output");
            if (values.contains("locations_output")) locationsOutput = takeOutput(values,"locations_output");
            if (args(1) != "-") values["source_draft"] = args(1);
        } else if (values.contains("output") || values.contains("locations_output")) usage();
        request.update(live::prepareAssetAction(arguments[0],arguments[1],std::move(values)));
        request["id"] = id.empty() ? requestId() : id;
    } else if (action == "npc_model") {
        if (arguments.size() < 2) usage();
        if (!request.contains("session"))
            throw ForgeError(ErrorKind::Conflict,"Set ELDORIA_FORGE_SESSION after joining the workspace");
        request["id"] = id.empty() ? requestId() : id;
        request["draft"] = args(0);
        request["arguments"] = fields(arguments.subspan(1));
    } else if (action == "preview_clear") {
        require(1);
        request["preview_id"] = queryNumber<std::uint64_t>(args(0));
    } else if (action == "preview_set" || action == "commit_set" || action == "compensate" || action == "prepare_release") {
        require(action == "commit_set" || action == "preview_set" ? 2 : 1);
        if (!request.contains("session"))
            throw ForgeError(ErrorKind::Conflict, "Set ELDORIA_FORGE_SESSION after joining the workspace");
        request["id"] = id.empty() ? requestId() : id;
        request["commit_revision"] = queryNumber<std::uint64_t>(args(0));
        if (action == "commit_set" || action == "preview_set") {
            auto members = readJson(arguments[1]);
            if (!members.is_array() || members.empty())
                throw ForgeError(ErrorKind::Recipe, "Expected a nonempty array of draft revisions");
            request["members"] = std::move(members);
        }
    } else if (action == "annotate") {
        if (arguments.size() != 2 && arguments.size() != 3) usage();
        request["annotation"] = {{"kind",args(0)},{"code",args(1)}};
        if (arguments.size() == 3) request["annotation"]["target"] = args(2);
    } else if (action == "status") {
        if (!arguments.empty()) {
            constexpr std::string_view prefix = "draft=";
            if (args(0) != "--compact" || arguments.size() > 2)
                throw ForgeError(ErrorKind::Recipe,"Use forge live status [--compact [draft=NAME]]");
            request["compact"] = true;
            if (arguments.size() == 2) {
                if (!args(1).starts_with(prefix) || args(1).size() == prefix.size())
                    throw ForgeError(ErrorKind::Recipe,"Use forge live status --compact draft=NAME");
                request["draft"] = args(1).substr(prefix.size());
            }
        }
    } else if (action == "leave") require(0);
    else if (action == "events" || action == "wait") {
        if (action == "wait" && arguments.size() == 2) output = arguments[1];
        else require(1);
        request[action == "wait" ? "operation" : "after"] = queryNumber<std::uint64_t>(arguments[0]);
        request["timeout_ms"] = 20000u;
    } else if (action == "export-plan") {
        require(1);
        output = arguments[0];
    } else {
        if (arguments.empty()) usage();
        request["draft"] = args(0);
        if (action == "open" || action == "apply" || action == "batch" || action == "reset_definition" || action == "deliver" || action == "undo" || action == "redo" || action == "save_document" || action == "discard_document" || action == "abandon_document" || action == "history_policy" || action == "expand_world" || action == "reservations" || action == "reserve_region") {
            request["id"] = id.empty() ? requestId() : id;
            if (arguments.size() < 2) usage();
            if (action == "open") {
                request["target"] = fields(arguments.subspan(2));
                request["target"]["type"] = args(1);
                for (const char* key:{"shared","document","project_revision","commands"}) if (request["target"].contains(key)) {
                    request[key] = request["target"].at(key);
                    request["target"].erase(key);
                }
            } else {
                request["revision"] = queryNumber<std::uint64_t>(arguments[1]);
                if (action == "deliver") request["options"] = fields(arguments.subspan(2));
                else if (action == "reset_definition") {
                    const auto options = fields(arguments.subspan(2));
                    for (const auto& [key, value] : options.items()) {
                        if (key != "fields" && key != "basis") usage();
                        request[key] = value;
                    }
                    if (!options.contains("basis")) request["basis"] = "draft";
                }
                else if (action == "undo" || action == "redo" || action == "save_document" ||
                         action == "discard_document" || action == "abandon_document") { require(2); }
                else if (action == "history_policy" || action == "expand_world" || action == "reservations" || action == "reserve_region") {
                    const auto options = fields(arguments.subspan(2));
                    for (const auto& [key, value] : options.items()) {
                        if (key == "policy" || key == "regions" || key == "enabled" || key == "region" || key == "assignee") request[key] = value;
                        else usage();
                    }
                }
                else if (action == "batch") {
                    require(3);
                    request["op"] = "apply";
                    request["commands"] = readJson(arguments[2]);
                } else {
                    if (arguments.size() < 3) usage();
                    auto command = fields(arguments.subspan(3));
                    command["type"] = args(2);
                    request["commands"] = json::array({command});
                }
            }
        } else if (action == "request_handoff") {
            require(3);
            if (generation || asynchronous) usage();
            request["revision"] = queryNumber<std::uint64_t>(args(1));
            request["generation"] = queryNumber<std::uint64_t>(args(2));
        } else if (action == "take_over") {
            if (arguments.size() < 3 || generation) usage();
            if (!request.contains("session"))
                throw ForgeError(ErrorKind::Conflict, "Set ELDORIA_FORGE_SESSION after joining the workspace");
            request["id"] = id.empty() ? requestId() : id;
            request["revision"] = queryNumber<std::uint64_t>(args(1));
            request["generation"] = queryNumber<std::uint64_t>(args(2));
            const auto options = fields(arguments.subspan(3));
            for (const auto& [key,value] : options.items()) {
                if (key == "assignee" && value.is_string() && !value.get_ref<const std::string&>().empty())
                    request[key] = value;
                else if (key == "region" && value.is_number_unsigned() && value.get<std::uint64_t>() <= 65535)
                    request[key] = value;
                else usage();
            }
        } else if (action == "inspect") {
            if (arguments.size() >= 2) {
                request["query"] = args(1);
                request["arguments"] = fields(arguments.subspan(2));
            }
        } else if (action == "capture" || action == "pick") {
            if (arguments.size() < 2) usage();
            if (action == "pick") {
                if (arguments.size() < 3) usage();
                request["x"] = queryNumber<float>(arguments[1]);
                request["y"] = queryNumber<float>(arguments[2]);
                request["capture"] = fields(arguments.subspan(3));
            } else {
                output = arguments[1];
                request["capture"] = fields(arguments.subspan(2));
            }
        } else if (action == "export") {
            if (arguments.size() == 3 && args(2) == "--symbolic") request["symbolic"] = true;
            else require(2);
            output = arguments[1];
        } else usage();
    }
    if (generation) {
        if (!request.contains("revision") && action != "asset") usage();
        request["generation"] = *generation;
    }
    LiveConnection fallback(socket);
    auto& connection = persistent ? *persistent : fallback;
    LiveReply reply;
    if (action == "playtest" && request.at("action") == "wait") {
        reply = waitForPlaytest(socket,request);
    } else if (action == "playtest" && request.contains("id")) {
        try {
            reply = connection.request(request);
        } catch (const std::exception& error) {
            // The editor may have applied the command before a lost reply.
            // Give the caller its retry key and never reissue it automatically.
            reply.document = {{"ok",false},{"category","io"},{"message",error.what()}};
        }
        reply.document["request_id"] = request.at("id");
    } else reply = connection.request(request);
    if (!asynchronous && action != "playtest" && reply.document.value("state","") == "queued" && action != "wait") {
        const auto operation = reply.document.at("operation");
        do {
            reply = connection.request({{"op","wait"},{"operation",operation},{"timeout_ms",20000u},{"client","forge-auto-wait"}});
        } while (reply.document.value("state","") == "queued" || reply.document.value("state","") == "running");
    }
    if (reply.document.value("ok",false)) {
        if (tokenOnly) {
            std::cout << reply.document.at("session").get<std::string>() << '\n';
            return 0;
        }
        if (!output.empty()) {
            if (action == "asset") {
                live::writeAssetExport(reply.document,output,locationsOutput);
                reply.document.erase("output");
                reply.document.erase("locations_output");
            } else if (!reply.attachment.empty()) writeFile(output, reply.attachment);
            else if (action == "playtest") throw ForgeError(ErrorKind::Operation,"Playtest PNG attachment is missing");
            else if (action == "project") throw ForgeError(ErrorKind::Operation,"NPC preview attachment is missing");
            else if (action == "export") writeFile(output, reply.document.at("recipe").dump(2) + '\n');
            else if (action == "export-plan") writeFile(output, reply.document.at("plan").dump(2) + '\n');
        }
    }
    if (compact && reply.document.value("ok",false) && reply.document.value("incremental",false)) {
        auto& assets = reply.document.at("assets").get_ref<json::array_t&>();
        reply.document["total_assets"] = assets.size();
        const auto count = reply.document.at("staged_steps").get<std::size_t>();
        if (count < assets.size()) assets.erase(assets.begin(),assets.end()-count);
    }
    std::cout << reply.document.dump() << '\n';
    return reply.document.value("ok",false) ? 0 : 1;
}

int runLiveCommands(std::span<char*> arguments) {
    return runOne(arguments);
}
