#pragma once

#include <cstdint>
#include <string>

#include <nlohmann/json.hpp>

namespace eld::elforge {

// Values captured at click time. The host checks both the project revision
// and this exact slot before reusing or opening the editable document.
struct NpcComponentEditor {
    std::uint16_t npcId, slot, modelId;
    bool dialogueHead;
    std::uint64_t projectRevision;
    bool shared = false;

    nlohmann::json request(const std::string& session, const std::string& draft) const {
        return {{"op","npc_model"},{"id","open-"+draft},{"draft",draft},{"session",session},
            {"arguments",{{"id",npcId},{"part",dialogueHead ? "head" : "body"},{"slot",slot},
                {"model",modelId},{"project_revision",projectRevision},
                {"scope",shared ? "shared" : "private"}}}};
    }
};

}
