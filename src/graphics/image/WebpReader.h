#pragma once

#include <filesystem>
#include <stdexcept>
#include <string>

#include "image/RgbaImage.h"

namespace eld::graphics {

enum class WebpReadErrorKind {
    File,
    Signature,
    Dimensions,
    Animation,
    Data
};

class WebpReadError : public std::runtime_error {
public:
    WebpReadError(WebpReadErrorKind kind, const std::string& message)
        : std::runtime_error(message), kind_(kind) {}

    WebpReadErrorKind kind() const noexcept { return kind_; }

private:
    WebpReadErrorKind kind_;
};

class WebpReader {
public:
    RgbaImage read(std::span<const std::uint8_t> bytes) const;
    RgbaImage read(const std::filesystem::path& path) const;
};

}
