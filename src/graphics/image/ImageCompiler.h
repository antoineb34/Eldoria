#pragma once

#include <stdexcept>

#include "image/RgbaImage.h"
#include "image/IndexedImage.h"

namespace eld::graphics {

enum class PalettePolicy {
    Exact
};

enum class TransparentRgbPolicy {
    Reject,
    Discard
};

struct ImageCompileOptions {
    PalettePolicy palette = PalettePolicy::Exact;
    TransparentRgbPolicy transparentRgb = TransparentRgbPolicy::Reject;
};

enum class ImageCompileErrorKind {
    Policy,
    Dimensions,
    PixelCount,
    Alpha,
    TransparentRgb,
    Palette
};

class ImageCompileError : public std::invalid_argument {
public:
    ImageCompileError(ImageCompileErrorKind kind, const char* message)
        : std::invalid_argument(message), kind_(kind) {}

    ImageCompileErrorKind kind() const noexcept { return kind_; }

private:
    ImageCompileErrorKind kind_;
};

class ImageCompiler {
public:
    assets::image::IndexedImage compile(const RgbaImage& image, const ImageCompileOptions& options = {}) const;
};

}
