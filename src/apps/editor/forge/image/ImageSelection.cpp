#include "image/ImageSelection.h"

#include <algorithm>
#include <cmath>
#include <deque>
#include <type_traits>

#include "session/Validation.h"

namespace eld::forge {
namespace {

void requireBounds(const graphics::RgbaImage& image, Rectangle bounds) {
    if (!bounds.width || !bounds.height || bounds.origin.x >= image.width || bounds.origin.y >= image.height ||
        bounds.width > image.width - bounds.origin.x || bounds.height > image.height - bounds.origin.y) {
        throw ForgeError(ErrorKind::Selection, "Selection bounds are outside the image");
    }
}

bool polygonContains(const Polygon& polygon, double x, double y) {
    bool inside = false;
    auto previous = polygon.points.back();
    for (auto current : polygon.points) {
        if ((previous.y > y) != (current.y > y)) {
            const auto edge = previous.x + (y - previous.y) *
                (double(current.x) - previous.x) / (double(current.y) - previous.y);
            if (x < edge) inside = !inside;
        }
        previous = current;
    }
    return inside;
}

}

bool withinColour(graphics::Rgba p, graphics::Rgba q, std::uint8_t tolerance) {
    return std::max({std::abs(int(p.red) - q.red), std::abs(int(p.green) - q.green),
                     std::abs(int(p.blue) - q.blue), std::abs(int(p.alpha) - q.alpha)}) <= tolerance;
}

BitmapMask connectedPixels(const graphics::RgbaImage& image, ConnectedRegion region, const BitmapMask* boundary) {
    requireBounds(image, {region.seed, 1, 1});
    if (std::uint64_t{image.width} * image.height != image.pixels.size() ||
        (boundary && (boundary->width != image.width || boundary->height != image.height ||
                      boundary->pixels.size() != image.pixels.size()))) {
        throw ForgeError(ErrorKind::Selection, "Invalid image or connected selection mask");
    }
    const auto initial = std::size_t{region.seed.y} * image.width + region.seed.x;
    BitmapMask result{image.width, image.height, std::vector<std::uint8_t>(image.pixels.size())};
    std::deque<std::size_t> pending;
    // Masked pixels block traversal, even when another island matches the seed.
    const auto push = [&](std::size_t index) {
        if (!result.pixels[index] && (!boundary || boundary->pixels[index]) &&
            withinColour(image.pixels[index], image.pixels[initial], region.tolerance)) {
            result.pixels[index] = 1;
            pending.push_back(index);
        }
    };
    push(initial);
    while (!pending.empty()) {
        const auto index = pending.front();
        pending.pop_front();
        if (index % image.width) push(index - 1);
        if (index % image.width + 1 < image.width) push(index + 1);
        if (index >= image.width) push(index - image.width);
        if (index + image.width < image.pixels.size()) push(index + image.width);
    }
    return result;
}

ImageSelection selectPixels(const graphics::RgbaImage& image, const SelectionShape& shape) {
    if (!image.width || !image.height || std::uint64_t{image.width} * image.height != image.pixels.size()) {
        throw ForgeError(ErrorKind::Selection, "Cannot select pixels of an invalid image");
    }
    BitmapMask result{image.width, image.height, {}};
    std::visit([&](const auto& selection) {
        using T = std::decay_t<decltype(selection)>;
        if constexpr (!std::is_same_v<T, ConnectedRegion> && !std::is_same_v<T, BitmapMask>)
            result.pixels.resize(image.pixels.size());
        if constexpr (std::is_same_v<T, BitmapMask>) {
            if (selection.width != image.width || selection.height != image.height ||
                selection.pixels.size() != image.pixels.size() ||
                std::ranges::any_of(selection.pixels, [](auto value) { return value > 1; })) {
                throw ForgeError(ErrorKind::Selection, "Mask dimensions or bits are invalid");
            }
            result.pixels = selection.pixels;
        } else if constexpr (std::is_same_v<T, EntireImage>) {
            std::ranges::fill(result.pixels, 1);
        } else if constexpr (std::is_same_v<T, MatchingColour> || std::is_same_v<T, ColourRange>) {
            std::uint8_t tolerance = 0;
            if constexpr (std::is_same_v<T, ColourRange>) tolerance = selection.tolerance;
            for (std::size_t i = 0; i < image.pixels.size(); ++i) {
                result.pixels[i] = withinColour(image.pixels[i], selection.colour, tolerance);
            }
        } else if constexpr (std::is_same_v<T, ConnectedRegion>) {
            result = connectedPixels(image, selection);
        } else if constexpr (std::is_same_v<T, Polygon>) {
            if (selection.points.size() < 3 || selection.points.size() > 4096 ||
                std::ranges::any_of(selection.points, [&](Point p) { return p.x > image.width || p.y > image.height; })) {
                throw ForgeError(ErrorKind::Selection, "Polygon needs three or more in-bounds grid vertices");
            }
            for (std::size_t y = 0; y < image.height; ++y) {
                for (std::size_t x = 0; x < image.width; ++x) {
                    result.pixels[y * image.width + x] = polygonContains(selection, x + .5, y + .5);
                }
            }
        } else {
            const auto bounds = [&] {
                if constexpr (std::is_same_v<T, Ellipse>) return selection.bounds;
                else return selection;
            }();
            requireBounds(image, bounds);
            for (std::size_t y = 0; y < bounds.height; ++y) {
                for (std::size_t x = 0; x < bounds.width; ++x) {
                    bool inside = true;
                    if constexpr (std::is_same_v<T, Ellipse>) {
                        const auto dx = 2 * (x + .5) / bounds.width - 1;
                        const auto dy = 2 * (y + .5) / bounds.height - 1;
                        inside = dx * dx + dy * dy <= 1;
                    }
                    result.pixels[(bounds.origin.y + y) * image.width + bounds.origin.x + x] = inside;
                }
            }
        }
    }, shape);

    ImageSelection selection{std::move(result), 0, {}};
    Point min{image.width, image.height}, max{0, 0};
    for (std::size_t i = 0; i < selection.mask.pixels.size(); ++i) {
        if (!selection.mask.pixels[i]) continue;
        ++selection.count;
        const auto x = static_cast<std::uint32_t>(i % image.width);
        const auto y = static_cast<std::uint32_t>(i / image.width);
        min = {std::min(min.x, x), std::min(min.y, y)};
        max = {std::max(max.x, x), std::max(max.y, y)};
    }
    if (selection.count) selection.bounds = Rectangle{min, max.x - min.x + 1, max.y - min.y + 1};
    return selection;
}

}
