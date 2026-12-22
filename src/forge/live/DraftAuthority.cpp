#include "live/DraftAuthority.h"

#include "session/Validation.h"

namespace eld::forge::live {
namespace {
[[noreturn]] void conflict(const std::string& message) {
    throw ForgeError(ErrorKind::Conflict,message);
}
}

void DraftAuthority::checkGeneration(const Json& input, bool local, bool transfer) const {
    if (!input.contains("generation")) {
        // The embedded editor submits its observed revision under the host
        // lock. Every transfer advances that revision, including handback.
        if (!transfer && (generation == 0 || local)) return;
        conflict("Read the current draft generation before writing");
    }
    const auto& supplied = input.at("generation");
    if (!supplied.is_number_unsigned() || supplied != generation)
        conflict("Draft authority changed. Stop writing and refresh the workspace.");
}

bool DraftAuthority::holdsRegion(const std::string& participant) const {
    if (!reservationsEnabled) return false;
    for (const auto& assignee : reservations) if (assignee == participant) return true;
    return false;
}

void DraftAuthority::requireWholeDraft(const std::string& participant) const {
    if (owner != participant) conflict("Forge draft is owned by " + owner);
    if (reservationsEnabled) {
        for (const auto& [key,assignee] : reservations.items()) {
            if (assignee != participant)
                conflict("Return region " + key + " to the owner before changing the whole world");
        }
    }
}

DraftAuthority::Json DraftAuthority::transfer(const std::string& draft, const std::string& actor,
        const std::string& destination, const std::string& editor, const std::string& coordinator,
        std::optional<std::uint16_t> region) {
    const auto key = region ? std::to_string(*region) : std::string{};
    if (region && (!reservationsEnabled || !reservations.contains(key)))
        conflict("Take over a region with an active reservation");
    const auto previous = region ? reservations.at(key).get<std::string>() : owner;
    if (destination == previous) conflict("Participant already controls this selection");
    if (actor != editor && actor != previous) {
        if (region || actor != coordinator || destination != actor || previous == editor || displaced.contains(actor))
            conflict("Only the current controller can delegate this selection");
    }
    if (region) {
        if (displaced.contains(destination)) conflict("Return draft authority before assigning this participant a region");
        reservations[key] = destination;
    } else {
        displaced.insert(previous);
        displaced.erase(destination);
        owner = destination;
        for (auto& assignee : reservations) if (assignee == previous) assignee = destination;
    }
    Json notice{{"draft",draft},{"previous_owner",previous},{"new_owner",destination},
        {"generation",++generation},{"action","stop"}};
    if (region) notice["region"] = *region;
    return notice;
}

DraftAuthority::Json DraftAuthority::authorizeEdit(const std::string& draft, const std::string& actor,
        const std::string& editor, bool shared, const std::set<std::uint16_t>& affected) {
    const bool manual = actor == editor;
    if (!manual && displaced.contains(actor))
        conflict("Authority was handed off. Stop writing this draft.");
    std::optional<std::uint16_t> claim;
    bool unreserved = false;
    for (const auto region : affected) {
        const auto key = std::to_string(region);
        if (!reservationsEnabled || !reservations.contains(key)) {
            unreserved = true;
        } else if (reservations.at(key) != actor) {
            if (!manual) conflict("Region " + key + " is reserved by " + reservations.at(key).get<std::string>());
            if (claim) conflict("Take over each reserved region before a cross-region edit");
            claim = region;
        }
    }
    if (claim) {
        if (unreserved) conflict("Take over the reserved region before a cross-region edit");
        return transfer(draft,actor,actor,editor,{},claim);
    }
    if (owner == actor) return nullptr;
    if (holdsRegion(actor) && !unreserved) return nullptr;
    if (manual) return transfer(draft,actor,actor,editor,{});
    if (!shared) conflict("Forge draft is owned by " + owner);
    return nullptr;
}

}
