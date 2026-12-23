#pragma once

#include <nlohmann/json_fwd.hpp>

namespace eld::cache { class Cache; }
namespace eld::forge {
class WorldInspection;

// Advisory diagnostics. Intersecting objects are sometimes intentional.
nlohmann::json auditScene(const WorldInspection& map, const cache::Cache& assets,
                          const nlohmann::json& arguments);
}
