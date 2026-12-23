#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>

namespace eld::cache { class Cache; }

namespace eld::forge {

// ElForge keys identify display metadata. They never address a filesystem path.
std::string assetCatalogKey(const cache::Cache& cache, std::string_view family, std::uint16_t id);

class AssetAliases {
public:
    static std::filesystem::path pathFor(const std::filesystem::path& cache);
    static std::string normalize(std::string text);

    // Refresh once per browser frame, rather than statting the file per row.
    void open(const std::filesystem::path& path);
    std::string alias(const std::string& key) const;
    const std::map<std::string, std::string>& entries() const { return aliases_; }

    // Empty value clears the alias. Empty expected means the key must be absent.
    bool rename(const std::string& key, const std::string& value,
                std::optional<std::string_view> expected = {});

private:
    struct Stamp {
        std::uintmax_t device, inode, size;
        std::intmax_t seconds, nanos;
        bool operator==(const Stamp&) const = default;
    };
    static std::optional<Stamp> stamp(const std::filesystem::path& path);

    std::filesystem::path path_;
    std::optional<Stamp> stamp_;
    std::map<std::string, std::string> aliases_;
};

}
