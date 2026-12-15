#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <vector>

#include "animation/FrameData.h"
#include "animation/FrameDecoder.h"
#include "cache/Cache.h"

namespace eld::animation {

class FrameStore {
public:
    explicit FrameStore(const eld::cache::Cache& cache);

    FrameStore(const FrameStore&) = delete;
    FrameStore& operator=(const FrameStore&) = delete;

    const FrameSetData& data(std::uint16_t fileId) const;
    std::optional<Frame> findFrame(std::uint16_t frameId) const;

    std::vector<std::uint16_t> listIds() const;
    bool contains(std::uint16_t fileId) const;
    std::size_t count() const;

private:
    std::shared_ptr<const FrameSetData> loadSet(std::uint16_t fileId) const;
    void indexFrames() const;

    eld::cache::Store store_;
    FrameDecoder decoder_;
    mutable std::map<std::uint16_t, std::shared_ptr<const FrameSetData>> sets_;
    mutable std::optional<std::map<std::uint16_t, Frame>> frames_;
};

}
