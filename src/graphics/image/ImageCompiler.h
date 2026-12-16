#pragma once

#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include "image/IndexedImage.h"
#include "image/RgbaImage.h"

namespace eld::graphics {

enum class PalettePolicy { Exact, Quantize };
enum class TransparentRgbPolicy { Reject, Discard };

struct ImageFrameLayout {
    std::uint16_t canvasWidth, canvasHeight;
    std::uint8_t offsetX, offsetY;
};

struct ImageCompileOptions {
    PalettePolicy palette = PalettePolicy::Exact;
    TransparentRgbPolicy transparentRgb = TransparentRgbPolicy::Reject;
    const assets::image::IndexedImage* original = nullptr;
    std::uint16_t frame = 0;
    bool preservePalette = true;
    bool resizeCanvas = false;
    std::optional<assets::image::PixelOrder> order;
    std::optional<std::uint8_t> alphaThreshold;
    std::optional<ImageFrameLayout> layout;
};

enum class ImageCompileErrorKind { Policy, Dimensions, PixelCount, Alpha, TransparentRgb, Palette };

class ImageCompileError : public std::invalid_argument {
public:
    ImageCompileError(ImageCompileErrorKind kind, const char* message)
        : std::invalid_argument(message), kind_(kind) {}
    ImageCompileErrorKind kind() const noexcept { return kind_; }

private:
    ImageCompileErrorKind kind_;
};

struct ImageCompilation {
    assets::image::IndexedImage image;
    std::size_t originalColours = 0;
    std::size_t resultingColours = 0;
    bool quantized = false;
    double maxColourError = 0;
    double meanColourError = 0;
    std::size_t transparencyChanges = 0;
    std::size_t changedTransparencyFromOriginal = 0;
    std::vector<std::string> layoutChanges;
    std::vector<std::string> warnings;
};

class ImageCompiler {
public:
    // Source pixels describe the stored frame bounds. An original preserves the other frames.
    ImageCompilation compile(const RgbaImage& image, const ImageCompileOptions& options = {}) const;
};

}
