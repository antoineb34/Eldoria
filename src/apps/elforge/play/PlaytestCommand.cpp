#include "play/PlaytestCommand.h"
#include "session/Validation.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <string_view>

namespace eld::elforge {
namespace {
using Json = nlohmann::json;
using forge::ErrorKind;
using forge::ForgeError;

[[noreturn]] void invalid(const std::string& message) {
    throw ForgeError(ErrorKind::Recipe, message);
}

std::uint64_t number(const Json& request, const char* field, std::uint64_t max = UINT64_MAX) {
    const auto it = request.find(field);
    if (it == request.end() || !it->is_number_integer() ||
        (!it->is_number_unsigned() && it->get<std::int64_t>() < 0) || it->get<std::uint64_t>() > max)
        invalid(std::string("Expected ") + field + " as an integer from 0 to " + std::to_string(max));
    return it->get<std::uint64_t>();
}

void fields(const Json& value, std::initializer_list<std::string_view> required,
            std::initializer_list<std::string_view> optional = {}) {
    for (auto key : required)
        if (!value.contains(key)) invalid("Missing playtest field " + std::string(key));
    for (const auto& [name, field] : value.items()) {
        if (name == "action") continue;
        if (std::ranges::find(required, name) == required.end() &&
            std::ranges::find(optional, name) == optional.end())
            invalid("Unexpected playtest field " + name);
        if (name != "profile" && name != "working") number(value, name.c_str());
    }
}
}

PlaytestCommand PlaytestCommand::parse(const Json& request) {
    if (!request.is_object() || !request.contains("action") || !request["action"].is_string())
        invalid("Expected a playtest action");
    PlaytestCommand cmd;
    cmd.action = request.at("action").get<std::string>();
    const auto& action = cmd.action;
    if (action == "list") {
        fields(request, {});
        return cmd;
    }
    if (action == "start") {
        fields(request, {}, {"profile", "working", "preview_id", "near_npc", "x", "y", "plane"});
        if (request.contains("profile")) {
            if (!request["profile"].is_string()) invalid("Expected a gameplay profile name");
            cmd.profile = request["profile"].get<std::string>();
            if (cmd.profile.empty() || cmd.profile.size() > 64 ||
                cmd.profile.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-")
                    != std::string::npos) invalid("Invalid gameplay profile name");
        }
        if (request.contains("working")) {
            if (!request["working"].is_boolean()) invalid("Use working=true or working=false");
            cmd.working = request["working"].get<bool>();
        }
        if (request.contains("preview_id")) {
            cmd.previewId = number(request,"preview_id");
            if (!cmd.working || !cmd.previewId)
                invalid("preview_id requires working=true and a positive preview ID");
        }
        if (request.contains("near_npc")) {
            cmd.nearNpc = static_cast<std::uint32_t>(number(request, "near_npc", UINT32_MAX));
            if (!*cmd.nearNpc) invalid("near_npc must be a positive gameplay ID");
        }
        if (request.contains("x") || request.contains("y") || request.contains("plane")) {
            if (cmd.nearNpc) invalid("Specify near_npc or an exact x, y and plane");
            cmd.spawn = world::TilePosition{static_cast<int>(number(request,"x",16383)),
                static_cast<int>(number(request,"y",16383)), static_cast<int>(number(request,"plane",3))};
        }
        return cmd;
    }
    if (action == "focus" || action == "capture" || action == "close" || action == "release")
        fields(request, {"tab"});
    else if (action == "camera") {
        if (request.size()!=5) invalid("Camera requires tab, orbit_yaw, orbit_pitch and distance");
        const auto range = [&](const char* name, double low, double high) {
            const auto it = request.find(name);
            if (it == request.end() || !it->is_number() || !std::isfinite(it->get<double>()) ||
                *it < low || *it > high)
                invalid(std::string("Expected ") + name + " from " + std::to_string(low) + " to " + std::to_string(high));
        };
        range("orbit_yaw",-1000,1000);
        range("orbit_pitch",.15,1.35);
        range("distance",4,30);
    } else if (action == "inspect") {
        fields(request, {"tab"}, {"radius"});
        if (request.contains("radius")) cmd.radius = static_cast<int>(number(request, "radius", 12));
    } else if (action == "events") {
        fields(request, {"tab"}, {"since"});
        if (request.contains("since")) cmd.since = static_cast<std::uint32_t>(number(request, "since", UINT32_MAX));
    } else if (action == "walk") fields(request, {"tab","x","y"}, {"plane"});
    else if (action == "equip" || action == "unequip")
        fields(request, {"tab","slot"}, {"inventory_revision","equipment_revision"});
    else if (action == "attack") fields(request, {"tab","npc","generation"});
    else if (action == "loot") fields(request, {"tab","pile"});
    else if (action == "drop") fields(request, {"tab","slot","quantity"}, {"inventory_revision"});
    else if (action == "chop" || action == "mine") fields(request, {"tab","object","revision"});
    else if (action == "light") fields(request, {"tab","tinderbox_slot","log_slot"}, {"inventory_revision"});
    else if (action == "cancel") fields(request, {"tab","sequence"});
    else invalid("Unknown playtest action " + action);
    cmd.tab = number(request, "tab");
    if (!cmd.tab) invalid("Use a tab identifier returned by playtest start or list");
    return cmd;
}

bool PlaytestCommand::submitsInput() const {
    return action == "camera" || action == "walk" || action == "equip" || action == "unequip" || action == "attack" ||
        action == "loot" || action == "drop" || action == "chop" || action == "mine" ||
        action == "light" || action == "cancel";
}

void PlaytestCommand::authorize(const std::string& participant, const std::string& owner,
                                bool focused, bool healthy) const {
    if (owner.empty() || participant != owner)
        throw ForgeError(ErrorKind::Conflict, "This playtest is under manual or another participant's control");
    if (!healthy && action != "close" && action != "release" && action != "focus")
        throw ForgeError(ErrorKind::Operation, "Playtest stopped. Inspect the tab error with playtest list");
    if (!focused && submitsInput())
        throw ForgeError(ErrorKind::Conflict, "Playtest paused. Focus the tab before sending player input");
}

Json playtestEvents(const Json& snapshot, std::uint32_t since) {
    const auto tick = snapshot.at("tick").get<std::uint32_t>();
    if (since > tick) invalid("Event cursor is ahead of this playtest's current tick");
    auto events = Json::array();
    const auto oldest = snapshot.value("events_since", 0u);
    for (const auto& entry : snapshot.at("events"))
        if (entry.at("tick").get<std::uint32_t>() > since) events.push_back(entry);
    return {{"tick",tick}, {"events_since",oldest}, {"truncated",since < oldest}, {"events",std::move(events)}};
}

}
