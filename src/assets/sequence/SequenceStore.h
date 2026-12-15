#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <string_view>
#include <vector>

#include "animation/AnimationData.h"
#include "animation/FrameStore.h"
#include "archive/Archive.h"
#include "cache/Cache.h"
#include "sequence/SequenceData.h"
#include "sequence/SequenceDecoder.h"

namespace eld::sequence {

class SequenceStore {
public:
    explicit SequenceStore(
        const eld::cache::Cache& cache
    );

    SequenceStore(
        const eld::cache::Cache& cache,
        const eld::animation::FrameStore& frames
    );

    const SequenceData& data(
        std::uint16_t id
    ) const;

    std::shared_ptr<const eld::animation::AnimationData> animation(
        std::uint16_t id
    ) const;

    std::shared_ptr<const eld::animation::AnimationData> find(
        std::uint16_t id
    ) const;

    std::vector<std::uint16_t> listIds() const;

    bool contains(
        std::uint16_t id
    ) const;

    std::size_t count() const;

private:
    static constexpr auto Index =
        eld::cache::IndexId::Config;

    static constexpr std::uint16_t ArchiveId = 2;

    static constexpr std::string_view DataFile =
        "seq.dat";

    static constexpr std::string_view IndexFile =
        "seq.idx";

    SequenceData loadData(
        std::uint16_t id
    ) const;

    eld::archive::Archive archive_;

    SequenceDecoder decoder_;
    const eld::animation::FrameStore* frames_ = nullptr;

    mutable std::map<
        std::uint16_t,
        SequenceData
    > dataCache_;

    mutable std::map<
        std::uint16_t,
        std::shared_ptr<const eld::animation::AnimationData>
    > animationCache_;
};

}
