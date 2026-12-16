#include "metadata/FrameIndex.h"

#include <algorithm>
#include <limits>
#include <stdexcept>
#include <utility>

#include "binary/ByteReader.h"

namespace eld::assets::metadata {

FrameIndex::FrameIndex(std::vector<std::uint8_t> bytes) : bytes_(std::move(bytes)) {
    constexpr auto MaxFrames = std::size_t{std::numeric_limits<std::uint16_t>::max()} + 1;
    if (bytes_.size() % 2 || count() > MaxFrames) {
        throw std::runtime_error("Invalid native animation frame index size");
    }
}

std::optional<std::uint16_t> FrameIndex::find(std::uint16_t frame) const {
    if (frame >= count()) return std::nullopt;
    const auto word = binary::ByteReader(std::span(bytes()).subspan(std::size_t{frame} * 2)).readU16();
    return word == 0 ? std::nullopt : std::optional{static_cast<std::uint16_t>(word - 1)};
}

void FrameIndex::set(std::uint16_t frame, std::uint16_t file) {
    if (file == std::numeric_limits<std::uint16_t>::max()) {
        throw std::length_error("Animation index cannot encode another one-based file ID");
    }
    const auto offset = std::size_t{frame} * 2;
    bytes_.resize(std::max(bytes_.size(), offset + 2));
    bytes_.setU16(offset, static_cast<std::uint16_t>(file + 1));
}

}
