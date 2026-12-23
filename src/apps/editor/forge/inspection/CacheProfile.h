#pragma once

#include <filesystem>
#include <string_view>
#include <nlohmann/json_fwd.hpp>

namespace eld::forge {

// Existing 317 document keys, journal entries and release identities retain this name.
inline constexpr std::string_view NativeProfile = "317";

nlohmann::json nativeAssetCapabilities();
nlohmann::json inspectCacheProfile(const std::filesystem::path& root, bool verify);

}
