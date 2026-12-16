#pragma once

#include "binary/ByteWriter.h"

namespace eld::assets::metadata {

// Big-endian 16-bit version per cache file. Zero denotes no published version.
class VersionTable {
public:
    static constexpr std::size_t Width = 2;
    explicit VersionTable(std::vector<std::uint8_t> bytes);
    std::size_t count() const { return bytes_.size() / Width; }
    std::uint16_t get(std::uint16_t file) const;
    void set(std::uint16_t file, std::uint16_t version);
    const std::vector<std::uint8_t>& bytes() const { return bytes_.data(); }
    std::vector<std::uint8_t> takeBytes() { return bytes_.takeData(); }

    static std::uint16_t next(std::uint16_t current);
    static std::uint16_t trailer(std::span<const std::uint8_t> stored);
    static void appendTrailer(std::vector<std::uint8_t>& stored, std::uint16_t version);

private:
    binary::ByteWriter bytes_;
};

}
