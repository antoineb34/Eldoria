#include "diagnostics/Privacy.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <set>

#include "command/CommandCatalogue.h"

namespace eld::forge::diagnostics {
namespace {
using Json = nlohmann::json;

bool listed(std::string_view value, std::string_view words) {
    while (!words.empty()) {
        const auto next = words.find(' ');
        if (words.substr(0, next) == value) return true;
        if (next == words.npos) break;
        words.remove_prefix(next + 1);
    }
    return false;
}

const Json& catalogue() {
    static const auto document = Json::parse(CommandCatalogue{}.json());
    return document;
}

const std::set<std::string, std::less<>>& domainKeys() {
    static const auto result = [] {
        std::set<std::string, std::less<>> keys;
        for (const auto& command : catalogue().at("commands")) {
            for (const auto& [key, value] : command.at("parameters").items()) keys.insert(key);
        }
        for (const auto& fields : catalogue().at("definition_fields")) {
            if (!fields.is_object()) continue;
            for (const auto& [key, value] : fields.items()) keys.insert(key);
        }
        return keys;
    }();
    return result;
}

const std::set<std::string, std::less<>>& commandNames() {
    static const auto result = [] {
        std::set<std::string, std::less<>> names;
        for (const auto& command : catalogue().at("commands")) names.insert(command.at("name").get<std::string>());
        return names;
    }();
    return result;
}

bool field(std::string_view key) {
    constexpr std::string_view privateNames =
        "token session password passphrase secret credential credentials authorization cookie api_key access_key "
        "private_key file path directory uri url import input data source_native project workspace source file_path source_path text description";
    constexpr std::string_view names =
        "type family id ref kind ordinal modelId textureId animationId primaryFrameId secondaryFrameId "
        "regions region plane source_plane min max x y z width height distance yaw pitch roll from to frame "
        "part slot model face sequence scope project_revision uses native preview "
        "anchor area position depth style view destination camera focus focus_tile focus_group focus_placement "
        "target zoom pixels colour color bounds size strength scale model_preview animation_time_ms normals "
        "identification wireframe fov near far orthographic origin offset limit group name files fields "
        "frames models duration archive changed_regions ids frame_ids working_area preview_revision "
        "revision actual_revision expected_revision generation actual_generation expected_generation built_regions valid native_bytes delivered "
        "rendered_width rendered_height triangle_count vertices faces objects centre quantize_colour "
        "version commands options dimensions rotation_radians vertical_fov_radians background_rgba effective_plane "
        "environment ambient sun_colour sun_direction fog shadows pixel_mipmaps water_time_seconds sun_direction "
        "orthographic_scale orthographic_zoom field_of_view aspect_ratio center first_id last_id search_family destination_id";
    return !listed(key, privateNames) && (listed(key, names) || domainKeys().contains(key));
}

std::string enumText(std::string_view key, std::string_view value) {
    if (key == "ref") return label(value);
    constexpr std::string_view enumKeys = "type family kind archive view style model_preview projection falloff operation axis mode shape part scope";
    constexpr std::string_view values =
        "world model new_model fit_model image new image_file frame_set definition new_definition region body head private shared "
        "sprite texture media title location floor item npc sequence spot_animation message "
        "message_animation parameter varbit varp identity_kit frame "
        "tile path regions placements summary validate orbit front back left right top bottom iso isometric "
        "explicit lit_world gl_preview software_preview lit unlit textured shaded wireframe perspective orthographic editable compiled "
        "cube sphere cylinder cone plane box flat linear smooth constant raise lower flatten paint "
        "replace over x y z all none native off on";
    if (key == "type" && commandNames().contains(value)) return std::string(value);
    if ((listed(key, enumKeys) || key == "search_family") && listed(value, values)) return std::string(value);
    return "[redacted]";
}

Json safe(const Json& input, std::string_view key, unsigned depth, std::size_t& budget) {
    if (!budget || !depth) return nullptr;
    --budget;
    if (input.is_object()) {
        auto result = Json::object();
        for (const auto& [child, value] : input.items()) {
            if (!budget) break;
            if (field(child)) result[child] = safe(value, child, depth - 1, budget);
        }
        return result;
    }
    if (input.is_array()) {
        auto result = Json::array();
        for (const auto& value : input) {
            if (!budget) break;
            result.push_back(safe(value, key, depth - 1, budget));
        }
        return result;
    }
    if (input.is_string()) return enumText(key, input.get_ref<const std::string&>());
    return input.is_number() || input.is_boolean() ? input : Json(nullptr);
}

std::string knownOperation(std::string_view action) {
    if (listed(action, "status events wait join leave open asset npc_model project take_over apply deliver commit_set compensate prepare_release inspect capture pick export export-plan annotate "
                       "start stop request read write dataset")) return std::string(action);
    const auto& standalone = catalogue().at("actions");
    return standalone.contains(action) ? std::string(action) : "unknown";
}

std::string categoryFor(std::string_view operation, const Json& request) {
    if (listed(operation, "join leave")) return "connection";
    if (listed(operation, "open npc_model take_over") || (operation == "asset" && request.contains("action"))) return "draft";
    if (listed(operation, "apply execute commit")) return "authoring";
    if (listed(operation, "deliver commit_set compensate")) return "delivery";
    if (listed(operation, "publish-plan prepare_release")) return "publication";
    if (listed(operation, "validate validate-plan") ||
        (operation == "inspect" && request.contains("query") && request["query"] == "validate")) return "validation";
    if (listed(operation, "capture-pick capture-project checkpoint-pick checkpoint-asset checkpoint-query")) return "inspection";
    if (operation.starts_with("capture") || operation == "pick" || operation == "preview" ||
        operation == "compare-images" || operation.starts_with("checkpoint")) return "capture";
    if (listed(operation, "project inspect inspect-plan asset families uses list-assets world-query sample analyze checkpoint-asset checkpoint-query")) return "inspection";
    if (operation.starts_with("export") || operation == "canonicalize") return "export";
    if (operation == "annotate") return "annotation";
    if (listed(operation, "status events wait read write request")) return "socket";
    return "service";
}

void numberFields(Json& result, const Json& source, std::initializer_list<std::string_view> keys) {
    if (!source.is_object()) return;
    for (const auto key : keys) {
        if (source.contains(key) && (source[key].is_number() || source[key].is_boolean())) result[key] = source[key];
    }
}

}

std::string label(std::string_view value) {
    if (value.empty()) return {};
    if (value.size() > 40 || !std::ranges::all_of(value, [](unsigned char ch) {
            return (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') ||
                   (ch >= '0' && ch <= '9') || ch == '_' || ch == '-' || ch == '.';
        })) return "[redacted]";
    std::string lower(value);
    std::ranges::transform(lower, lower.begin(), [](unsigned char ch) { return std::tolower(ch); });
    constexpr std::array secretMarkers{"token", "password", "passwd", "secret", "credential", "bearer", "authorization",
        "api_key", "apikey", "private_key", "ghp_", "github_pat_", "sk-", "akia", "xoxb-", "xoxp-"};
    if (std::ranges::any_of(secretMarkers, [&](const auto* marker) { return lower.find(marker) != lower.npos; })) return "[redacted]";
    if (value.size() >= 20 && std::ranges::all_of(value, [](unsigned char ch) { return std::isxdigit(ch); })) return "[redacted]";
    if (std::ranges::count(value, '.') >= 2 && value.size() >= 24) return "[redacted]";
    return std::string(value);
}

std::string errorCategory(std::string_view value) {
    return listed(value, "recipe target selection operation compilation conflict publication busy io socket validation interrupted")
        ? std::string(value) : "operation";
}

std::string errorMessage(std::string_view category, std::string_view raw) {
    // Match whole fixed messages before copying. Exceptions can contain paths,
    // parameter values, or arbitrary strings supplied by an agent.
    constexpr std::array known{
        "Forge draft revision changed", "Unknown agent session token", "Forge operation queue is full",
        "Forge connection limit reached", "Forge draft name is unavailable", "The delivered Forge draft is frozen",
        "Request ID was used for a different command", "Agent name is already reserved; reconnect with its session token",
        "Forge operation is absent or has expired", "Only the designated world builder can open the shared world draft",
        "Expected 1–128 commands and at most 4096 commands in a draft", "Capture region or plane is absent",
        "Forge requests do not accept attachments", "Only the world builder can export the publication plan"
    };
    if (std::ranges::find(known, raw) != known.end()) return std::string(raw);
    if (raw.starts_with("Forge draft is owned by ")) return "Forge draft is owned by another agent";
    if (raw.starts_with("Forge draft is absent: ")) return "Forge draft is absent";
    if (raw.starts_with("Unknown recipe property: ")) return "Unknown recipe property";
    if (raw.starts_with("[json.exception.parse_error.")) return "Invalid JSON input";
    if (raw.starts_with("[json.exception.")) return "Unexpected JSON value";
    if (category == "validation") return "Validation reported invalid content";
    if (category == "interrupted") return "Operation ended without a recorded result";
    if (category == "socket") return "Socket communication failed";
    return "Forge " + std::string(category) + " failed";
}

Json domainFields(const Json& value) {
    std::size_t budget = 192;
    return safe(value, {}, 8, budget);
}

Json requestFields(const Json& request) {
    const auto op = knownOperation(request.value("op", ""));
    Json result{{"operation",op},{"category",categoryFor(op, request)}};
    if (request.contains("draft") && request["draft"].is_string()) result["target"] = label(request["draft"].get_ref<const std::string&>());
    if (request.contains("id") && request["id"].is_string()) result["request_id"] = label(request["id"].get_ref<const std::string&>());
    numberFields(result, request, {"revision"});
    if (op == "wait" && request.contains("operation") && request["operation"].is_number_unsigned()) {
        result["wait_job"] = request["operation"];
    }
    if (request.contains("trigger") &&
        (request["trigger"] == "camera-change" || request["trigger"] == "draft-refresh")) {
        result["trigger"] = request["trigger"];
    }
    if (op == "project") {
        const auto query = request.value("query", "");
        result["command"] = listed(query, "asset list uses npc") ? query : "unknown-query";
    } else if (op == "inspect") {
        const auto query = request.value("query", "summary");
        result["command"] = listed(query, "tile regions path placements summary validate model_native") ? query : "unknown-query";
    } else result["command"] = op;
    for (const auto key : {"target", "arguments", "capture", "options"}) {
        if (request.contains(key)) result["parameters"][key] = domainFields(request[key]);
    }
    numberFields(result["parameters"], request, {"x","y","generation","region"});
    if (request.contains("commands") && request["commands"].is_array()) {
        const auto& commands = request["commands"];
        result["command_count"] = commands.size();
        auto names = Json::array();
        auto details = Json::array();
        for (std::size_t i = 0; i < std::min<std::size_t>(128, commands.size()); ++i) {
            const auto& command = commands[i];
            const auto name = command.is_object() && command.contains("type") && command["type"].is_string()
                ? command["type"].get<std::string>() : std::string{};
            names.push_back(commandNames().contains(name) ? name : "unknown-command");
            if (i < 16) details.push_back(domainFields(command));
        }
        result["commands"] = std::move(names);
        result["parameters"]["commands"] = std::move(details);
        result["command_details_truncated"] = commands.size() > 16;
    }
    return result;
}

Json resultFields(const Json& reply) {
    Json result = Json::object();
    numberFields(result, reply, {"revision","actual_revision","expected_revision","preview_revision","delivered",
                                 "generation","actual_generation","expected_generation","project_revision"});
    for (const auto key : {"working_area","changed_regions"}) {
        if (reply.contains(key)) result[key] = domainFields(reply[key]);
    }
    if (reply.contains("assets") && reply["assets"].is_array()) {
        auto assets = Json::array();
        for (const auto& asset : reply["assets"]) {
            if (!asset.is_object()) continue;
            auto item = domainFields(asset);
            item["name"] = label(asset.value("name", ""));
            assets.push_back(std::move(item));
        }
        result["assets"] = std::move(assets);
    }
    if (reply.contains("capture") && reply["capture"].is_object()) result["capture"] = domainFields(reply["capture"]);
    if (reply.contains("result") && reply["result"].is_object()) {
        numberFields(result, reply["result"], {"valid","built_regions","native_bytes","width","height"});
        if (reply["result"].contains("issues") && reply["result"]["issues"].is_array()) {
            result["validation_issues"] = reply["result"]["issues"].size();
        }
    }
    return result;
}

Json annotationFields(const Json& fields) {
    if (!fields.is_object() || fields.size() < 2 || fields.size() > 3) throw std::invalid_argument("Invalid annotation fields");
    const auto kind = fields.value("kind", "");
    const auto code = fields.value("code", "");
    std::string_view codes;
    if (kind == "objective") codes = "terrain structure materials vegetation animation integration review publication";
    if (kind == "milestone") codes = "started draft-ready inspection-complete delivery-complete publication-complete";
    if (kind == "decision") codes = "reuse-asset create-asset revise-terrain batch-edits change-camera defer-work";
    if (kind == "blocker") codes = "waiting-for-asset waiting-for-agent waiting-for-review waiting-for-delivery queue-busy revision-conflict failed-validation missing-tool resolved";
    if (!listed(code, codes)) throw std::invalid_argument("Unknown annotation kind or code");
    Json result{{"kind",kind},{"code",code}};
    if (fields.contains("target")) {
        const auto target = label(fields["target"].get<std::string>());
        if (target.empty() || target == "[redacted]") throw std::invalid_argument("Invalid annotation target");
        result["target"] = target;
    }
    if (result.size() != fields.size()) throw std::invalid_argument("Unknown annotation field");
    return result;
}

Json sanitizedRecipe(const Json& recipe) {
    if (!recipe.is_object() || recipe.value("format", "") != "eldoria.forge" ||
        recipe.value("version", 0) != 1 || !recipe.at("target").is_object() || !recipe.at("commands").is_array() ||
        recipe.at("commands").size() > 4096) throw std::invalid_argument("Expected a Forge v1 recipe");
    auto commands = Json::array();
    for (const auto& command : recipe.at("commands")) commands.push_back(domainFields(command));
    return {{"format","eldoria.forge.diagnostic-recipe"},{"version",1},
            {"target",domainFields(recipe.at("target"))},{"commands",std::move(commands)}};
}

}
