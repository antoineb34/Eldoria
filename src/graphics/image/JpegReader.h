#pragma once

#include <filesystem>
#include <stdexcept>

#include "image/RgbaImage.h"

namespace eld::graphics {

enum class JpegReadErrorKind {
    File,
    Signature,
    Dimensions,
    Data
};

class JpegReadError : public std::runtime_error {
public:
    JpegReadError(JpegReadErrorKind kind, const std::string& message)
        : std::runtime_error(message), kind_(kind) {}

    JpegReadErrorKind kind() const noexcept { return kind_; }

private:
    JpegReadErrorKind kind_;
};

class JpegReader {
public:
    RgbaImage read(std::span<const std::uint8_t> bytes) const;
    RgbaImage read(const std::filesystem::path& path) const;
};

}
