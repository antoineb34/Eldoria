#pragma once

#include <filesystem>
#include <string>
#include <vector>
#include <nlohmann/json_fwd.hpp>

#include "apps/content/ProjectContent.h"

namespace eld::elforge {

std::vector<std::string> playtestProfiles(const std::filesystem::path& project,
                                          const std::string& world);

// destination lives beside the tab's private cache and is deleted with it.
// An unopened Forge profile reads the source pair. An open profile must supply
// both halves of the requested revision, even if one of them is empty.
app::content::ProjectContent freezePlaytestProject(
    const std::filesystem::path& project, const std::filesystem::path& destination,
    const std::string& world, const std::string& profile,
    const nlohmann::json& gameplay, bool committed);

}
