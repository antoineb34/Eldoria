#pragma once

#include <cstdint>
#include <map>
#include <string_view>

#include <nlohmann/json_fwd.hpp>

#include "graphics/appearance/NpcAppearanceBuilder.h"

namespace eld::forge {
class ModelSession;

namespace live {

using NpcOverrideMap = std::map<std::uint16_t,graphics::NpcModelOverrides>;

// The host supplies the pinned project view and symbolic per-occurrence copies.
// A requested PNG is returned as binary for transport in a LiveReply attachment.
nlohmann::json inspectNpc(const cache::Cache& cache, const nlohmann::json& arguments,
                          std::uint64_t projectRevision, std::string_view sourceSnapshot,
                          const graphics::NpcModelOverrides& overrides = {},
                          const NpcOverrideMap* projectOverrides = nullptr);

nlohmann::json modelNative(const ModelSession& session, const nlohmann::json& arguments);

// Search native references, prioritizing the selected NPC even outside the page.
nlohmann::json npcModelUses(const cache::Cache& cache, std::uint16_t modelId, std::uint16_t npcId,
                            std::uint16_t first = 0, std::uint16_t limit = 100,
                            const NpcOverrideMap* projectOverrides = nullptr);

}
}
