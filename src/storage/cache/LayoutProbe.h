#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace eld::cache {

// A filesystem inventory cannot establish a game's build or record codecs.
struct LayoutFile {
    std::string name;
    std::optional<std::uintmax_t> bytes;
    std::optional<unsigned> index;
    std::optional<std::uintmax_t> slots;
};

struct LayoutIssue {
    std::string code;
    std::string message;
};

struct LayoutReport {
    std::string layout = "unknown";
    std::string status = "unknown";
    std::string summary;
    std::vector<LayoutFile> files;
    std::vector<LayoutIssue> issues;

    bool compatible() const { return status == "compatible"; }
};

// Names and sizes only. Never opens a payload or creates files.
LayoutReport probeLayout(const std::filesystem::path& root);
void requireNativeLayout(const std::filesystem::path& root);

}
