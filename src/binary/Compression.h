#pragma once

#include <cstddef>
#include <cstdint>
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
    const std::vector<std::uint8_t>& bytes,
    CompressionType type
);

std::vector<std::uint8_t> decompress(
    const std::vector<std::uint8_t>& bytes,
    CompressionType type
);

}
