#pragma once

#include <filesystem>
#include <string>

namespace eld::forge {

// SHA-256 of the six cache filenames, byte counts and contents in native index order.
std::string cacheFingerprint(const std::filesystem::path& root);

}
