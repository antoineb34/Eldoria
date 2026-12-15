#pragma once

#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <vector>

namespace eld::binary {

enum class CompressionType {
    None,
    Gzip,
    Bzip2
};

constexpr std::size_t CompressionHeaderSize = 4;

CompressionType getCompressionType(
    std::span<const std::uint8_t> bytes
);

std::vector<std::uint8_t> compress(
    std::span<const std::uint8_t> bytes,
    CompressionType type
);

// Bounds the decoded byte count, including for uncompressed input.
std::vector<std::uint8_t> decompress(
    std::span<const std::uint8_t> bytes,
    CompressionType type,
    std::size_t outputLimit = std::numeric_limits<std::size_t>::max()
);

}
