#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include <nlohmann/json_fwd.hpp>

namespace eld::forge {

// Self-contained recipe input. Only the importing client opens a source path.
// Recipes carry the bytes and a pinned decoder contract for offline replay.
struct StagedInput {
    static constexpr std::size_t MaxBytes = 6 * 1024 * 1024;

    std::string format;
    std::vector<std::uint8_t> bytes;

    static StagedInput load(const std::filesystem::path& path, std::string format = {});
    static StagedInput read(const nlohmann::json& value);
    nlohmann::json describe() const;
    bool operator==(const StagedInput&) const = default;
};

}
