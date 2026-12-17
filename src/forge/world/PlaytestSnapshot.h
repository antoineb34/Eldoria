#pragma once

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
