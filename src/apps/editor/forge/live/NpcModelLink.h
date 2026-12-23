#pragma once

#include <cstdint>
#include <map>
#include <string>

#include <nlohmann/json_fwd.hpp>

#include "definition/DefinitionCommand.h"

namespace eld::forge::live {

// The definition's list position is part of the link, including repeated IDs.
// No native model is allocated until the linked model is committed.
struct NpcModelLink {
    std::uint16_t npc;
    bool head;
    std::uint16_t slot;
    std::uint16_t model;

    static NpcModelLink read(const nlohmann::json& arguments, std::uint64_t revision);
    DefinitionTarget target() const;
    bool sameSlot(const NpcModelLink& other) const;
    void check(const eld::npc::NpcDefinition& definition) const;
    nlohmann::json describe(bool active) const;
};

using NpcLinks = std::map<std::string,NpcModelLink>;

// Merge all selected occurrences on the same NPC into a single native write.
nlohmann::json linkNpcModels(const eld::npc::NpcDefinition& definition, const NpcLinks& links);

}
