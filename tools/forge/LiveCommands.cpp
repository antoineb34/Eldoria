#include "LiveCommands.h"

#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <limits>
#include <random>

#include "QueryArguments.h"
#include "live/LiveConnection.h"
#include "live/LiveService.h"
#include "session/Validation.h"

namespace {
using nlohmann::json;
using namespace eld::forge;
using namespace std::chrono_literals;

[[noreturn]] void usage() {
    throw ForgeError(ErrorKind::Recipe,
        "Usage: forge live [--socket PATH] [--id ID] [--async] "
        "serve CACHE STATE WORLD_BUILDER [PROJECT] | join AGENT [--token-only] | status | leave | events CURSOR | "
        "open DRAFT TARGET [key=JSON] | apply DRAFT REVISION COMMAND [key=JSON] | batch DRAFT REVISION FILE | "
        "undo DRAFT REVISION | redo DRAFT REVISION | save_document DRAFT REVISION | discard_document DRAFT REVISION | history_policy DRAFT REVISION policy=JSON | expand_world DRAFT REVISION regions=JSON | reservations DRAFT REVISION enabled=JSON | reserve_region DRAFT REVISION region=JSON assignee=JSON | inspect DRAFT [QUERY [key=JSON]] | deliver DRAFT REVISION [key=JSON] | capture DRAFT PNG [key=JSON] | "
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

std::string requestId() {
    const auto now = std::chrono::steady_clock::now().time_since_epoch().count();
    return std::to_string(now) + "-" + std::to_string(std::random_device{}());
}

template<class Bytes>
void writeFile(const std::filesystem::path& path, const Bytes& bytes) {
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    if (!file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()))) {
        throw ForgeError(ErrorKind::Operation,"Cannot write " + path.string());
    }
}

}

int runLiveCommands(std::span<char*> arguments) {
    auto socket = liveSocketPath();
    std::string id;
    bool asynchronous = false;
    while (!arguments.empty() && std::string_view(arguments.front()).starts_with("--")) {
        const std::string_view flag(arguments.front());
        if (flag == "--async") {
            asynchronous = true;
            arguments = arguments.subspan(1);
        } else if ((flag == "--socket" || flag == "--id") && arguments.size() > 1) {
            if (flag == "--socket") socket = arguments[1];
            else id = arguments[1];
            arguments = arguments.subspan(2);
        } else usage();
    }
    if (arguments.empty()) usage();
    const std::string_view action(arguments.front());
    arguments = arguments.subspan(1);
    if (action == "serve") {
        if (arguments.size() != 3 && arguments.size() != 4) usage();
        const auto project = arguments.size() == 4 ? std::filesystem::canonical(arguments[3]) : std::filesystem::path{};
        serveLiveForge({std::filesystem::canonical(arguments[0]), std::filesystem::absolute(arguments[1]),
                        std::filesystem::absolute(socket), arguments[2], project});
        return 0;
    }
    json request{{"op",action}};
    if (const char* session = std::getenv("ELDORIA_FORGE_SESSION"); session && *session) request["session"] = session;
    auto args = [&](std::size_t index) -> std::string_view { return arguments[index]; };
    auto require = [&](std::size_t count) { if (arguments.size() != count) usage(); };
    std::filesystem::path output;
    bool tokenOnly = false;
    if (action == "join") {
        if (arguments.size() == 2 && args(1) == "--token-only") tokenOnly = true;
        else require(1);
        request["agent"] = args(0);
    } else if (action == "annotate") {
        if (arguments.size() != 2 && arguments.size() != 3) usage();
        request["annotation"] = {{"kind",args(0)},{"code",args(1)}};
        if (arguments.size() == 3) request["annotation"]["target"] = args(2);
    } else if (action == "status" || action == "leave") require(0);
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
        if (action == "open" || action == "apply" || action == "batch" || action == "deliver" || action == "undo" || action == "redo" || action == "save_document" || action == "discard_document" || action == "history_policy" || action == "expand_world" || action == "reservations" || action == "reserve_region") {
            request["id"] = id.empty() ? requestId() : id;
            if (arguments.size() < 2) usage();
            if (action == "open") {
                request["target"] = fields(arguments.subspan(2));
                request["target"]["type"] = args(1);
                for (const char* key:{"shared","document"}) if (request["target"].contains(key)) {
                    request[key] = request["target"].at(key);
                    request["target"].erase(key);
                }
            } else {
                request["revision"] = queryNumber<std::uint64_t>(arguments[1]);
                if (action == "deliver") request["options"] = fields(arguments.subspan(2));
                else if (action == "undo" || action == "redo" || action == "save_document" ||
                         action == "discard_document") { require(2); }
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
    LiveConnection connection(socket);
    auto reply = connection.request(request);
    if (!asynchronous && reply.document.value("state","") == "queued" && action != "wait") {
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
            if (!reply.attachment.empty()) writeFile(output, reply.attachment);
            else if (action == "export") writeFile(output, reply.document.at("recipe").dump(2) + '\n');
            else if (action == "export-plan") writeFile(output, reply.document.at("plan").dump(2) + '\n');
        }
    }
    std::cout << reply.document.dump() << '\n';
    return reply.document.value("ok",false) ? 0 : 1;
}
