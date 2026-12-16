#pragma once

#include <optional>

#include "binary/ByteWriter.h"

namespace eld::assets::metadata {

// Global frame ID indexes a word. Zero is absent, otherwise the word is file ID plus one.
class FrameIndex {
public:
    explicit FrameIndex(std::vector<std::uint8_t> bytes);
    std::size_t count() const { return bytes_.size() / 2; }
    std::optional<std::uint16_t> find(std::uint16_t frame) const;
    void set(std::uint16_t frame, std::uint16_t file);
    const std::vector<std::uint8_t>& bytes() const { return bytes_.data(); }

private:
    binary::ByteWriter bytes_;
};

}
