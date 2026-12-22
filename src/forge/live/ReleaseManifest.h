#pragma once

#include <filesystem>
#include <nlohmann/json_fwd.hpp>

#include "live/LiveSocket.h"

namespace eld::forge::live {

// Clearing a review and making a commit durable share this exclusive lock.
// The separate publisher pins and rechecks the same inode before promotion.
Descriptor invalidateRelease(const std::filesystem::path& project, const std::filesystem::path& source);
std::filesystem::path writeRelease(const std::filesystem::path& project, const std::filesystem::path& source,
                                   const nlohmann::json& manifest);

}
