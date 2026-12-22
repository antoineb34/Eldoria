#include "publication/CompileOptions.h"

#include <cmath>

#include "command/RecipeJson.h"

namespace eld::forge {

using Json = nlohmann::json;

graphics::ImageCompileOptions readImageOptions(const Json& value) {
    recipe::keys(value, {"quantize", "discard_transparent_rgb", "resize_canvas", "preserve_palette",
                 "order", "alpha_threshold", "layout"});
    graphics::ImageCompileOptions options;
    if (value.value("quantize", false)) options.palette = graphics::PalettePolicy::Quantize;
    if (value.value("discard_transparent_rgb", false)) options.transparentRgb = graphics::TransparentRgbPolicy::Discard;
    options.resizeCanvas = value.value("resize_canvas", false);
    options.preservePalette = value.value("preserve_palette", true);
    if (const auto order = value.find("order"); order != value.end()) {
        if (*order == "row_major") options.order = assets::image::PixelOrder::RowMajor;
        else if (*order == "column_major") options.order = assets::image::PixelOrder::ColumnMajor;
        else throw ForgeError(ErrorKind::Recipe, "Invalid indexed image pixel order");
    }
    if (const auto alpha = value.find("alpha_threshold"); alpha != value.end()) {
        options.alphaThreshold = recipe::number<std::uint8_t>(*alpha);
    }
    if (const auto layout = value.find("layout"); layout != value.end()) {
        recipe::keys(*layout, {"canvas_width", "canvas_height", "offset_x", "offset_y"});
        options.layout = graphics::ImageFrameLayout{
            recipe::number<std::uint16_t>(layout->at("canvas_width")),
            recipe::number<std::uint16_t>(layout->at("canvas_height")),
            recipe::number<std::uint8_t>(layout->at("offset_x")),
            recipe::number<std::uint8_t>(layout->at("offset_y"))};
    }
    return options;
}

graphics::ModelCompileOptions readModelOptions(const Json& value) {
    recipe::keys(value, {"quantize_colour", "quantize_alpha",
                 "drop_non_native_attributes", "quantize_positions",
                 "normalize_texture_sampling", "max_uv_error"});
    const auto tolerance = value.value("max_uv_error", 0.00001);
    if (!std::isfinite(tolerance) || tolerance < 0.00001 || tolerance > 1.0)
        recipe::bad("Expected a UV error tolerance between 0.00001 and 1");
    return {.quantizeColor = value.value("quantize_colour", false),
            .quantizeAlpha = value.value("quantize_alpha", false),
            .dropNonNativeAttributes = value.value("drop_non_native_attributes", false),
            .quantizePositions = value.value("quantize_positions", false),
            .normalizeTextureSampling = value.value("normalize_texture_sampling", false),
            .maxUvError = tolerance};
}

}
