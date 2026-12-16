#include "metadata/ChecksumTable.h"

#include <algorithm>
#include <limits>
#include <stdexcept>
#include <utility>

#include <zlib.h>

#include "binary/ByteReader.h"

namespace eld::assets::metadata {

ChecksumTable::ChecksumTable(std::vector<std::uint8_t> bytes) : bytes_(std::move(bytes)) {
    constexpr auto MaxFiles = std::size_t{std::numeric_limits<std::uint16_t>::max()} + 1;
    if (bytes_.size() % Width || count() > MaxFiles) {
        throw std::runtime_error("Invalid native CRC table size");
    }
}

std::uint32_t ChecksumTable::get(std::uint16_t file) const {
    return file < count() ? binary::ByteReader(std::span(bytes()).subspan(std::size_t{file} * Width)).readU32() : 0;
}

void ChecksumTable::set(std::uint16_t file, std::uint32_t crc) {
    const auto offset = std::size_t{file} * Width;
    bytes_.resize(std::max(bytes_.size(), offset + Width));
    bytes_.setU32(offset, crc);
}

std::uint32_t ChecksumTable::compute(std::span<const std::uint8_t> compressed) {
    return static_cast<std::uint32_t>(crc32_z(0, compressed.data(), compressed.size()));
}

}
