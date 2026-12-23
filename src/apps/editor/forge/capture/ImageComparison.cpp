#include "capture/ImageComparison.h"

#include <algorithm>
#include <cstdlib>
#include <stdexcept>

#include <nlohmann/json.hpp>

namespace eld::forge {

bool compatibleCaptures(const nlohmann::json& first, const nlohmann::json& second) {
    using namespace std::string_view_literals;
    for (auto key : {"format"sv,"version"sv,"dimensions"sv,"projection"sv,"camera"sv,"style"sv,"environment"sv,
                    "background_rgba"sv,"coordinates"sv,"origin"sv,"effective_plane"sv,"renderer"sv,"driver"sv,"vendor"sv}) {
        if (!first.contains(key) || !second.contains(key) || first.at(key) != second.at(key)) return false;
    }
    return first.at("format") == "eldoria.capture" && first.at("version") == 1;
}

ImageComparison compareImages(const graphics::RgbaImage& first, const graphics::RgbaImage& second,
                              bool aligned, const graphics::RgbaImage* mask) {
    const auto valid = [](const auto& im) {
        return im.width > 0 && im.height > 0 && im.width <= 2048 && im.height <= 2048 &&
               im.pixels.size() == std::size_t(im.width)*im.height;
    };
    if (!valid(first) || !valid(second)) throw std::invalid_argument("Invalid or oversized comparison image");
    if (aligned && (first.width != second.width || first.height != second.height)) {
        throw std::invalid_argument("Aligned images must have identical dimensions");
    }
    if (mask && (!aligned || !valid(*mask) || mask->width != first.width || mask->height != first.height)) {
        throw std::invalid_argument("A comparison mask requires aligned images and matching dimensions");
    }
    ImageComparison result;
    result.aligned = aligned;
    auto& side = result.sideBySide;
    side.width = first.width + second.width;
    side.height = std::max(first.height,second.height);
    side.pixels.resize(std::size_t(side.width)*side.height,{25,25,25,255});
    const auto copy = [&](const auto& image, auto x) {
        for (std::size_t y=0; y<image.height; ++y) {
            auto from = image.pixels.begin()+y*image.width;
            std::copy_n(from,image.width,side.pixels.begin()+y*side.width+x);
        }
    };
    copy(first,0);
    copy(second,first.width);
    if (!aligned) return result;

    result.difference = {first.width,first.height,std::vector<graphics::Rgba>(first.pixels.size())};
    std::uint64_t sum = 0;
    for (std::uint32_t y=0; y<first.height; ++y) for (std::uint32_t x=0; x<first.width; ++x) {
        const auto i = std::size_t(y)*first.width+x;
        if (mask && !mask->pixels[i].alpha) continue;
        ++result.compared;
        const auto a = first.pixels[i];
        const auto b = second.pixels[i];
        const std::array errors{std::abs(a.red-b.red),std::abs(a.green-b.green),
                                std::abs(a.blue-b.blue),std::abs(a.alpha-b.alpha)};
        const auto maximum = *std::ranges::max_element(errors);
        sum += errors[0]+errors[1]+errors[2]+errors[3];
        result.maximumChannelError = std::max(result.maximumChannelError,static_cast<unsigned>(maximum));
        if (!maximum) continue;
        result.difference.pixels[i] = {255,static_cast<std::uint8_t>(255-maximum),32,255};
        ++result.changed;
        if (!result.changedBounds) result.changedBounds = std::array{x,y,x+1,y+1};
        auto& bounds = *result.changedBounds;
        bounds = {std::min(bounds[0],x),std::min(bounds[1],y),std::max(bounds[2],x+1),std::max(bounds[3],y+1)};
    }
    if (result.compared) result.meanAbsoluteChannelError = double(sum)/(result.compared*4);
    return result;
}

}
