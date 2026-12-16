#include "image/ImageOperation.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <type_traits>
#include <utility>

#include "session/Validation.h"

namespace eld::forge {
namespace {

using graphics::Rgba;
using graphics::RgbaImage;

constexpr std::size_t MaxPixels = 0xffffff - 2;

void requireRectangle(const RgbaImage& image, Rectangle bounds) {
    if (!bounds.width || !bounds.height || bounds.origin.x >= image.width || bounds.origin.y >= image.height ||
        bounds.width > image.width - bounds.origin.x || bounds.height > image.height - bounds.origin.y) {
        throw ForgeError(ErrorKind::Operation, "Operation rectangle exceeds the image");
    }
}

std::uint8_t channel(double value) {
    return static_cast<std::uint8_t>(std::lround(std::clamp(value, 0., 255.)));
}

void adjust(Rgba& p, double degrees, double saturation) {
    const auto [a, b, c] = std::array<double, 3>{p.red / 255., p.green / 255., p.blue / 255.};
    const auto max = std::max({a, b, c});
    const auto min = std::min({a, b, c});
    const auto delta = max - min;
    double hue = 0;
    if (delta != 0) {
        if (max == a) hue = (b - c) / delta;
        else if (max == b) hue = 2 + (c - a) / delta;
        else hue = 4 + (a - b) / delta;
    }
    hue = std::fmod(hue + degrees / 60, 6);
    if (hue < 0) hue += 6;
    const auto chroma = max * std::clamp((max ? delta / max : 0) + saturation, 0., 1.);
    const auto second = chroma * (1 - std::abs(std::fmod(hue, 2) - 1));
    const std::array palette{
        std::array{chroma, second, 0.}, std::array{second, chroma, 0.},
        std::array{0., chroma, second}, std::array{0., second, chroma},
        std::array{second, 0., chroma}, std::array{chroma, 0., second}
    };
    const auto [r, g, b2] = palette[static_cast<std::size_t>(hue)];
    const auto offset = max - chroma;
    p = {channel(255 * (r + offset)), channel(255 * (g + offset)), channel(255 * (b2 + offset)), p.alpha};
}

Rgba interpolate(const std::array<Rgba, 4>& samples, const std::array<double, 4>& weights) {
    double r = 0, g = 0, b = 0, alpha = 0;
    for (std::size_t i = 0; i < samples.size(); ++i) {
        const auto weight = weights[i] * samples[i].alpha;
        alpha += weight;
        r += weight * samples[i].red;
        g += weight * samples[i].green;
        b += weight * samples[i].blue;
    }
    if (!channel(alpha)) return {};
    return {channel(r / alpha), channel(g / alpha), channel(b / alpha), channel(alpha)};
}

Rgba over(Rgba source, Rgba destination) {
    if (source.alpha == 0) return destination;
    if (source.alpha == 255) return source;
    const auto remaining = (255 - source.alpha) / 255.;
    return interpolate({source, destination, {}, {}}, {1, remaining, 0, 0});
}

RgbaImage resize(const RgbaImage& input, const Resize& op) {
    auto output = blankImage(op.width, op.height);
    if (op.filter != ResizeFilter::Nearest && op.filter != ResizeFilter::Bilinear) {
        throw ForgeError(ErrorKind::Operation, "Unknown resize filter");
    }
    for (std::size_t y = 0; y < output.height; ++y) {
        for (std::size_t x = 0; x < output.width; ++x) {
            const auto sampleX = (x + .5) * input.width / output.width;
            const auto sampleY = (y + .5) * input.height / output.height;
            auto& pixel = output.pixels[y * output.width + x];
            if (op.filter == ResizeFilter::Nearest) {
                pixel = input.pixels[static_cast<std::size_t>(sampleY) * input.width + static_cast<std::size_t>(sampleX)];
            } else {
                const auto fx = std::clamp(sampleX - .5, 0., input.width - 1.);
                const auto fy = std::clamp(sampleY - .5, 0., input.height - 1.);
                const auto x0 = static_cast<std::size_t>(fx), y0 = static_cast<std::size_t>(fy);
                const auto x1 = std::min(x0 + 1, std::size_t{input.width - 1});
                const auto y1 = std::min(y0 + 1, std::size_t{input.height - 1});
                const auto wx = fx - x0, wy = fy - y0;
                pixel = interpolate({
                    input.pixels[y0 * input.width + x0], input.pixels[y0 * input.width + x1],
                    input.pixels[y1 * input.width + x0], input.pixels[y1 * input.width + x1]
                }, {(1 - wx) * (1 - wy), wx * (1 - wy), (1 - wx) * wy, wx * wy});
            }
        }
    }
    return output;
}

const ImageSelection* lookup(const ImageSelections& selections, const std::string& name) {
    if (name == "all") return nullptr;
    const auto found = selections.find(name);
    if (found == selections.end()) throw ForgeError(ErrorKind::Selection, "Selection does not exist: " + name);
    return &found->second;
}

void amount(double value, double max) {
    if (!std::isfinite(value) || std::abs(value) > max) throw ForgeError(ErrorKind::Operation, "Adjustment amount is out of range");
}

}

RgbaImage blankImage(std::uint32_t width, std::uint32_t height, Rgba fill) {
    const auto count = std::uint64_t{width} * height;
    if (!width || !height || width > 65535 || height > 65535 || count > MaxPixels) {
        throw ForgeError(ErrorKind::Operation, "Image dimensions exceed the editable range");
    }
    return {width, height, std::vector<Rgba>(count, fill)};
}

void applyImageOperation(RgbaImage& image, ImageSelections& selections, const ImageOperation& operation) {
    std::visit([&](const auto& op) {
        using T = std::decay_t<decltype(op)>;
        if constexpr (std::is_same_v<T, Resize>) {
            image = resize(image, op);
            selections.clear();
        } else if constexpr (std::is_same_v<T, Crop>) {
            requireRectangle(image, op.bounds);
            auto cropped = blankImage(op.bounds.width, op.bounds.height);
            for (std::size_t y = 0; y < cropped.height; ++y) {
                const auto from = (op.bounds.origin.y + y) * image.width + op.bounds.origin.x;
                std::copy_n(image.pixels.begin() + from, cropped.width, cropped.pixels.begin() + y * cropped.width);
            }
            image = std::move(cropped);
            selections.clear();
        } else if constexpr (std::is_same_v<T, Rotate>) {
            const int turns = (op.quarterTurns % 4 + 4) % 4;
            for (int i = 0; i < turns; ++i) {
                auto rotated = blankImage(image.height, image.width);
                for (std::size_t y = 0; y < image.height; ++y) {
                    for (std::size_t x = 0; x < image.width; ++x) {
                        rotated.pixels[x * rotated.width + image.height - 1 - y] = image.pixels[y * image.width + x];
                    }
                }
                image = std::move(rotated);
            }
            if (turns) selections.clear();
        } else if constexpr (std::is_same_v<T, FlipHorizontal> || std::is_same_v<T, FlipVertical>) {
            for (std::size_t y = 0; y < image.height; ++y) {
                auto first = image.pixels.begin() + y * image.width;
                if constexpr (std::is_same_v<T, FlipHorizontal>) {
                    std::reverse(first, first + image.width);
                } else if (y < image.height / 2) {
                    std::swap_ranges(first, first + image.width,
                                     image.pixels.begin() + (image.height - y - 1) * image.width);
                }
            }
            selections.clear();
        } else if constexpr (std::is_same_v<T, ReplaceRaster>) {
            if (!op.source.width || !op.source.height || op.source.width > 65535 || op.source.height > 65535 ||
                op.source.pixels.size() > MaxPixels || std::uint64_t{op.source.width} * op.source.height != op.source.pixels.size()) {
                throw ForgeError(ErrorKind::Operation, "Replacement raster dimensions or pixel count are invalid");
            }
            image = op.source;
            selections.clear();
        } else if constexpr (std::is_same_v<T, Blit>) {
            requireRectangle(image, {op.origin, op.source.width, op.source.height});
            if (std::uint64_t{op.source.width} * op.source.height != op.source.pixels.size()) {
                throw ForgeError(ErrorKind::Operation, "Blit source pixel count is invalid");
            }
            for (std::size_t y = 0; y < op.source.height; ++y) {
                for (std::size_t x = 0; x < op.source.width; ++x) {
                    auto& pixel = image.pixels[(op.origin.y + y) * image.width + op.origin.x + x];
                    pixel = over(op.source.pixels[y * op.source.width + x], pixel);
                }
            }
        } else if constexpr (std::is_same_v<T, DuplicateFrame> || std::is_same_v<T, ReorderFrames>) {
            throw ForgeError(ErrorKind::Operation, "Frame operations require a sprite session");
        } else {
            const auto* selected = lookup(selections, op.selection);
            if constexpr (std::is_same_v<T, HueShift>) amount(op.degrees, 360);
            if constexpr (std::is_same_v<T, Saturation> || std::is_same_v<T, Brightness> || std::is_same_v<T, Contrast>) amount(op.amount, 1);
            for (std::size_t i = 0; i < image.pixels.size(); ++i) {
                auto& pixel = image.pixels[i];
                const bool keep = !selected || selected->mask.pixels[i];
                if constexpr (std::is_same_v<T, ApplyMask>) {
                    if (!keep) pixel = {};
                } else if (keep) {
                    if constexpr (std::is_same_v<T, Fill>) pixel = op.colour;
                    else if constexpr (std::is_same_v<T, ReplaceColour>) {
                        if (withinColour(pixel, op.from, op.tolerance)) pixel = op.to;
                    } else if (pixel.alpha) {
                        if constexpr (std::is_same_v<T, HueShift>) {
                            if (op.degrees) adjust(pixel, op.degrees, 0);
                        } else if constexpr (std::is_same_v<T, Saturation>) {
                            if (op.amount) adjust(pixel, 0, op.amount);
                        } else if constexpr (std::is_same_v<T, Brightness>) {
                            pixel = {channel(pixel.red + op.amount * 255), channel(pixel.green + op.amount * 255),
                                     channel(pixel.blue + op.amount * 255), pixel.alpha};
                        } else {
                            const auto transform = [&](auto input) { return channel(127.5 + (input - 127.5) * (1 + op.amount)); };
                            pixel = {transform(pixel.red), transform(pixel.green), transform(pixel.blue), pixel.alpha};
                        }
                    }
                }
            }
        }
    }, operation);
}

}
