#pragma once

#include <filesystem>
#include <string>
#include <nlohmann/json_fwd.hpp>

#include "command/CommandSequence.h"

namespace eld::forge::live {

class Workspace;

// Both clients perform local I/O before or after the host request. Paths never
// enter an authoring transaction and exports never grant the host write access.
nlohmann::json prepareAssetAction(std::string action, std::string draft, nlohmann::json arguments);
void writeAssetExport(const nlohmann::json& response, const std::filesystem::path& file,
                      const std::filesystem::path& locations = {});

std::string assetFamily(const CommandTarget& target);
CommandTarget assetSourceTarget(const nlohmann::json& arguments);

// Resolve a command against the same working view used by the editor.
nlohmann::json assetRecipe(const Workspace& workspace, const std::string& action,
                           const nlohmann::json& arguments);

}
