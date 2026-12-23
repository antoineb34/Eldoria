#pragma once

#include <functional>
#include <cstdlib>
#include <stdexcept>
#include "publication/CacheFingerprint.h"


#include <filesystem>
#include <string>
#include <vector>

#include "world/WorldSession.h"

namespace eld::forge {

class PlaytestSnapshot {
public:
    PlaytestSnapshot(
        const std::filesystem::path& source,
        const WorldSession& session);


    using Publisher = std::function<void(
        const std::filesystem::path&)>;

    PlaytestSnapshot(
        const std::filesystem::path& source,
        const Publisher& publish) {

        namespace fs = std::filesystem;

        auto pattern =
            (fs::temp_directory_path() /
             "eldoria-project-playtest-XXXXXX").string();

        const auto directory = ::mkdtemp(pattern.data());

        if (!directory)
            throw std::runtime_error(
                "Cannot create project playtest directory");

        root_ = directory;
        cache_ = root_ / "cache";

        try {
            sourceFingerprint_ = cacheFingerprint(source);

            publish(cache_);

            fingerprint_ = cacheFingerprint(cache_);

            if (cacheFingerprint(source) != sourceFingerprint_)
                throw std::runtime_error(
                    "Source cache changed during playtest preparation");

        } catch (...) {
            std::error_code ignored;
            fs::remove_all(root_, ignored);
            throw;
        }
    }

    ~PlaytestSnapshot() noexcept;

    PlaytestSnapshot(const PlaytestSnapshot&) = delete;
    PlaytestSnapshot& operator=(const PlaytestSnapshot&) = delete;

    const std::filesystem::path& cache() const { return cache_; }

    const std::string& sourceFingerprint() const {
        return sourceFingerprint_;
    }

    const std::string& fingerprint() const {
        return fingerprint_;
    }

    const std::vector<assets::region::RegionId>& regions() const {
        return regions_;
    }

private:
    std::filesystem::path root_;
    std::filesystem::path cache_;
    std::string sourceFingerprint_;
    std::string fingerprint_;
    std::vector<assets::region::RegionId> regions_;
};

}
