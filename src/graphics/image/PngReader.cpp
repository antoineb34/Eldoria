#include "image/PngReader.h"

#include <cstring>
#include <fstream>
#include <memory>
#include <string>

#include <spng.h>

namespace eld::graphics {
namespace {

constexpr std::size_t MaxDecodedBytes = 256 * 1024 * 1024;
constexpr std::size_t MaxFileBytes = MaxDecodedBytes + 1024 * 1024;

void check(int error) {
    if (error == SPNG_OK) {
        return;
    }
    auto kind = PngReadErrorKind::Data;
    switch (error) {
        case SPNG_ESIGNATURE:
            kind = PngReadErrorKind::Signature;
            break;
        case SPNG_EWIDTH:
        case SPNG_EHEIGHT:
        case SPNG_EUSER_WIDTH:
        case SPNG_EUSER_HEIGHT:
        case SPNG_EOVERFLOW:
            kind = PngReadErrorKind::Dimensions;
            break;
    }
    throw PngReadError(kind, std::string("Invalid PNG: ") + spng_strerror(error));
}

int readSpan(spng_ctx*, void* source, void* destination, std::size_t size) {
    auto& bytes = *static_cast<std::span<const std::uint8_t>*>(source);
    if (size > bytes.size()) {
        return SPNG_IO_EOF;
    }
    std::memcpy(destination, bytes.data(), size);
    bytes = bytes.subspan(size);
    return SPNG_OK;
}

void readIndexed(spng_ctx* context, const spng_ihdr& header, RgbaImage& image) {
    spng_plte palette{};
    check(spng_get_plte(context, &palette));
    spng_trns transparency{};
    const auto transparencyResult = spng_get_trns(context, &transparency);
    if (transparencyResult != SPNG_ECHUNKAVAIL) {
        check(transparencyResult);
    }
    std::size_t size = 0;
    check(spng_decoded_image_size(context, SPNG_FMT_PNG, &size));
    std::vector<std::uint8_t> indices(size);
    check(spng_decode_image(context, indices.data(), size, SPNG_FMT_PNG, 0));

    // libspng unfilters and deinterlaces the packed samples. Check each
    // sample against PLTE before expanding it to RGBA.
    const auto rowBytes = size / header.height;
    const auto mask = (1u << header.bit_depth) - 1u;
    for (std::size_t y = 0; y < header.height; ++y) {
        for (std::size_t x = 0; x < header.width; ++x) {
            const auto bit = x * header.bit_depth;
            const auto sample = (indices[y * rowBytes + bit / 8] >> (8 - header.bit_depth - bit % 8)) & mask;
            if (sample >= palette.n_entries) {
                throw PngReadError(PngReadErrorKind::Data, "PNG palette sample exceeds PLTE");
            }
            const auto& color = palette.entries[sample];
            const auto alpha = sample < transparency.n_type3_entries ? transparency.type3_alpha[sample] : 255;
            image.pixels[y * header.width + x] = {color.red, color.green, color.blue,
                                                  static_cast<std::uint8_t>(alpha)};
        }
    }
}

}

PngReadError::PngReadError(PngReadErrorKind kind, const std::string& message)
    : std::runtime_error(message), kind_(kind) {}

RgbaImage PngReader::read(std::span<const std::uint8_t> bytes) const {
    if (bytes.size() < 8) {
        throw PngReadError(PngReadErrorKind::Signature, "Truncated PNG signature");
    }
    if (bytes.size() > MaxFileBytes) {
        throw PngReadError(PngReadErrorKind::Data, "PNG exceeds the input size limit");
    }

    const std::unique_ptr<spng_ctx, decltype(&spng_ctx_free)> context(spng_ctx_new(0), spng_ctx_free);
    if (!context) {
        throw std::bad_alloc();
    }
    check(spng_set_png_stream(context.get(), readSpan, &bytes));
    check(spng_set_crc_action(context.get(), SPNG_CRC_ERROR, SPNG_CRC_ERROR));
    check(spng_set_chunk_limits(context.get(), MaxDecodedBytes, MaxDecodedBytes));

    spng_ihdr header{};
    check(spng_get_ihdr(context.get(), &header));
    constexpr auto MaxPixels = MaxDecodedBytes / sizeof(Rgba);
    if (header.width == 0 || header.height == 0 || header.width > MaxPixels / header.height) {
        throw PngReadError(PngReadErrorKind::Dimensions, "PNG exceeds the decoded pixel limit");
    }

    const auto pixels = std::size_t{header.width} * header.height;
    RgbaImage image{header.width, header.height, std::vector<Rgba>(pixels)};
    if (header.color_type == SPNG_COLOR_TYPE_INDEXED) {
        readIndexed(context.get(), header, image);
    } else {
        std::size_t size = 0;
        check(spng_decoded_image_size(context.get(), SPNG_FMT_RGBA8, &size));
        if (size != pixels * sizeof(Rgba)) {
            throw PngReadError(PngReadErrorKind::Dimensions, "PNG decoded byte count is inconsistent");
        }
        check(spng_decode_image(context.get(), image.pixels.data(), size, SPNG_FMT_RGBA8, SPNG_DECODE_TRNS));
    }
    check(spng_decode_chunks(context.get()));
    if (!bytes.empty()) {
        throw PngReadError(PngReadErrorKind::Data, "PNG has trailing data after IEND");
    }
    return image;
}

RgbaImage PngReader::read(const std::filesystem::path& path) const {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    const auto size = file.tellg();
    if (size < 0 || size > static_cast<std::streamoff>(MaxFileBytes)) {
        throw PngReadError(PngReadErrorKind::File, "Cannot read PNG file: " + path.string());
    }
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
    if (!file.seekg(0) || !file.read(reinterpret_cast<char*>(bytes.data()), size)) {
        throw PngReadError(PngReadErrorKind::File, "Cannot read PNG file: " + path.string());
    }
    return read(bytes);
}

}
