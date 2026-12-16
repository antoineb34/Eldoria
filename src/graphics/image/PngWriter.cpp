#include "../../diagnostics/Profile.h"

#include "image/PngWriter.h"

#include <cstdlib>
#include <fstream>
#include <memory>
#include <stdexcept>
#include <spng.h>

namespace eld::graphics {

std::vector<std::uint8_t> PngWriter::encode(const RgbaImage& image) const {
    const eld::diagnostics::Scope timing(eld::diagnostics::Stage::ImageEncoding);
    if (!image.width || !image.height ||
        std::uint64_t{image.width} * image.height != image.pixels.size() ||
        image.pixels.size() > 256u * 1024 * 1024 / sizeof(Rgba)) {
        throw std::invalid_argument("Invalid dimensions or pixel count for PNG");
    }
    const std::unique_ptr<spng_ctx, decltype(&spng_ctx_free)> encoder(spng_ctx_new(SPNG_CTX_ENCODER), spng_ctx_free);
    if (!encoder) throw std::bad_alloc();
    const auto check = [](int result) {
        if (result != SPNG_OK) throw std::runtime_error(spng_strerror(result));
    };
    check(spng_set_option(encoder.get(), SPNG_ENCODE_TO_BUFFER, 1));
    spng_ihdr header{image.width, image.height, 8, SPNG_COLOR_TYPE_TRUECOLOR_ALPHA, 0, 0, 0};
    check(spng_set_ihdr(encoder.get(), &header));
    const auto pixels = image.bytes();
    check(spng_encode_image(encoder.get(), pixels.data(), pixels.size(), SPNG_FMT_PNG, SPNG_ENCODE_FINALIZE));
    std::size_t size = 0;
    int error = 0;
    const std::unique_ptr<void, decltype(&std::free)> buffer(spng_get_png_buffer(encoder.get(), &size, &error), std::free);
    check(error);
    const auto* data = static_cast<const std::uint8_t*>(buffer.get());
    return {data, data + size};
}

void PngWriter::write(const std::filesystem::path& path, const RgbaImage& image) const {
    const auto encoded = encode(image);
    std::ofstream output(path, std::ios::binary);
    output.write(reinterpret_cast<const char*>(encoded.data()), static_cast<std::streamsize>(encoded.size()));
    output.close();
    if (!output) throw std::runtime_error("Could not write PNG: " + path.string());
}

}
