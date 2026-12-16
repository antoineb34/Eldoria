#pragma once

#include "binary/ByteWriter.h"

namespace eld::assets::metadata {

// Big-endian CRC32 per cache file, over the compressed bytes before the version trailer.
class ChecksumTable {
public:
    static constexpr std::size_t Width = 4;
    explicit ChecksumTable(std::vector<std::uint8_t> bytes);
    std::size_t count() const { return bytes_.size() / Width; }
    std::uint32_t get(std::uint16_t file) const;
    void set(std::uint16_t file, std::uint32_t crc);
    const std::vector<std::uint8_t>& bytes() const { return bytes_.data(); }
    std::vector<std::uint8_t> takeBytes() { return bytes_.takeData(); }

    static std::uint32_t compute(std::span<const std::uint8_t> compressed);

private:
    binary::ByteWriter bytes_;
};

}
