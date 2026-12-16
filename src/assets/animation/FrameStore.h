#pragma once

#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <unordered_map>
#include <vector>

#include "animation/FrameDecoder.h"
#include "cache/Cache.h"

namespace eld::assets::animation {

struct CreatedFrameSet {
    std::uint16_t fileId;
    std::vector<std::uint16_t> frameIds;
};

class FrameStore {
public:
    enum class Access { ReadOnly, IsolatedStaging };

    explicit FrameStore(const eld::cache::Cache& cache, Access access = Access::ReadOnly);

    std::shared_ptr<const FrameSet> read(std::uint16_t fileId) const;
    std::shared_ptr<const FrameSet> find(std::uint16_t fileId) const;
    std::vector<std::uint16_t> listIds() const;
    bool contains(std::uint16_t fileId) const;
    std::size_t count() const;
    std::optional<FrameReference> findFrame(std::uint16_t frameId) const;

    std::uint16_t create(const FrameSet& frameSet);
    // Allocate global IDs in frame order for a compiled set with provisional IDs.
    CreatedFrameSet createAllocatingIds(const FrameSet& frameSet);
    void update(std::uint16_t fileId, const FrameSet& frameSet);
    void refresh();
    std::uint64_t revision() const;

private:
    struct FrameLocation {
        std::uint16_t fileId;
        std::size_t index;
    };

    std::shared_ptr<const FrameSet> readLocked(std::uint16_t fileId) const;
    const std::unordered_map<std::uint16_t, FrameLocation>& indexLocked() const;
    void clearLocked();
    std::uint16_t publishLocked(std::optional<std::uint16_t> fileId, const FrameSet& frameSet);
    void requireStaging() const;

    eld::cache::Store files_;
    eld::cache::Store config_;
    Access access_;
    FrameDecoder decoder_;
    mutable std::mutex mutex_;
    mutable std::unordered_map<std::uint16_t, std::shared_ptr<const FrameSet>> sets_;
    mutable std::optional<std::unordered_map<std::uint16_t, FrameLocation>> frames_;
    std::uint64_t revision_ = 0;
};

}
