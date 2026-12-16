#include "metadata/VersionTable.h"

#include <algorithm>
#include <limits>
#include <stdexcept>
#include <utility>

#include "binary/ByteReader.h"

namespace eld::assets::metadata {

VersionTable::VersionTable(std::vector<std::uint8_t> bytes) : bytes_(std::move(bytes)) {
    constexpr auto MaxFiles = std::size_t{std::numeric_limits<std::uint16_t>::max()} + 1;
    if (bytes_.size() % Width || count() > MaxFiles) {
        throw std::runtime_error("Invalid native version table size");
    }
}

std::uint16_t VersionTable::get(std::uint16_t file) const {
    return file < count() ? binary::ByteReader(std::span(bytes()).subspan(std::size_t{file} * Width)).readU16() : 0;
}

void VersionTable::set(std::uint16_t file, std::uint16_t version) {
    const auto offset = std::size_t{file} * Width;
    bytes_.resize(std::max(bytes_.size(), offset + Width));
    bytes_.setU16(offset, version);
}

std::uint16_t VersionTable::next(std::uint16_t current) {
    return static_cast<std::uint16_t>(current % std::numeric_limits<std::uint16_t>::max() + 1);
}

std::uint16_t VersionTable::trailer(std::span<const std::uint8_t> stored) {
    if (stored.size() < Width) {
        throw std::runtime_error("Missing native version trailer");
    }
    return binary::ByteReader(stored.last(Width)).readU16();
}

void VersionTable::appendTrailer(std::vector<std::uint8_t>& stored, std::uint16_t version) {
    stored.push_back(static_cast<std::uint8_t>(version >> 8));
    stored.push_back(static_cast<std::uint8_t>(version));
}

}
