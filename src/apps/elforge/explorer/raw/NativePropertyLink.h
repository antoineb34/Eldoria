#pragma once

#include "binary/BinaryLayout.h"
#include "binary/ByteRange.h"

#include <initializer_list>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace eld::elforge {

struct NativePropertyLink {
    std::string assetKey;
    std::string payload;
    std::optional<std::uint64_t> revision;
    std::string label;
    eld::binary::ByteRange range;
};

// Decoder-recorded semantic spans take precedence over whole opcode records.
// A default that is omitted by the codec has no link. Repeated/disjoint
// records are returned individually, never as one fabricated enclosing range.
inline std::vector<eld::binary::BinaryField> definitionFieldRanges(
    const eld::binary::BinaryLayout& layout, std::string_view field,
    std::initializer_list<unsigned> opcodes, std::size_t size) {

    std::vector<eld::binary::BinaryField> ranges;
    for (const auto& span:layout.fields())
        if (span.name==field && eld::binary::ByteRange{span.offset,span.size}.fits(size))
            ranges.push_back(span);
    if (!ranges.empty()) return ranges;

    for (const auto& section:layout.sections()) {
        for (const auto opcode:opcodes) {
            if (section.name.starts_with(std::to_string(opcode)+" - ") &&
                eld::binary::ByteRange{section.offset,section.size}.fits(size) && section.size) {
                // Flags are encoded by their opcode alone. Other fields link
                // directly to the value bytes, not the preceding opcode.
                const auto skip=section.size>1 ? 1u : 0u;
                ranges.push_back({section.name,section.offset+skip,section.size-skip});
                break;
            }
        }
    }
    return ranges;
}

} // namespace eld::elforge
