#pragma once

#include <filesystem>
#include <stdexcept>

#include "image/RgbaImage.h"

namespace eld::graphics {

enum class PngReadErrorKind {
    File,
    Signature,
    Dimensions,
    Data
};

class PngReadError : public std::runtime_error {
public:
    PngReadError(PngReadErrorKind kind, const std::string& message);
    PngReadErrorKind kind() const noexcept { return kind_; }

private:
    PngReadErrorKind kind_;
};

class PngReader {
public:
    RgbaImage read(std::span<const std::uint8_t> bytes) const;
    RgbaImage read(const std::filesystem::path& path) const;
};

}
