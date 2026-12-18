#pragma once

#include <cstddef>
#include <optional>

namespace eld::binary {

struct ByteRange {
    std::size_t offset = 0;
    std::size_t size = 0;

    constexpr bool fits(std::size_t total) const noexcept {
        return offset <= total && size <= total-offset;
    }

    constexpr bool contains(std::size_t position) const noexcept {
        return position >= offset &&
               position-offset < size;
    }
};

enum class MappingKind {
    Exact,
    Compressed
};

// Describes the bytes occupied by a child in its parent.
// A compressed child has a known stored extent, but no
// direct correspondence between decoded byte offsets.
struct ByteMapping {
    ByteRange parentRange;
    std::size_t childSize = 0;
    MappingKind kind = MappingKind::Exact;

    constexpr bool valid(std::size_t parentSize) const noexcept {
        return parentRange.fits(parentSize) &&
            (kind == MappingKind::Compressed ||
             parentRange.size == childSize);
    }

    constexpr std::optional<ByteRange>
    map(ByteRange childRange) const noexcept {
        if (kind != MappingKind::Exact ||
            parentRange.size != childSize ||
            !childRange.fits(childSize))
            return std::nullopt;

        return ByteRange{
            parentRange.offset + childRange.offset,
            childRange.size
        };
    }
};

} // namespace eld::binary
