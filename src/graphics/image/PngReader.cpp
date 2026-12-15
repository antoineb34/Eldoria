#include "image/PngReader.h"

#include <fstream>
#include <limits>
#include <memory>
#include <string>

#include <spng.h>

namespace eld::image {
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
    check(spng_set_png_buffer(context.get(), bytes.data(), bytes.size()));
    check(spng_set_crc_action(context.get(), SPNG_CRC_ERROR, SPNG_CRC_ERROR));
    check(spng_set_chunk_limits(context.get(), MaxDecodedBytes, MaxDecodedBytes));

    spng_ihdr header{};
    check(spng_get_ihdr(context.get(), &header));
    constexpr auto MaxPixels = MaxDecodedBytes / sizeof(Rgba);
    if (header.width == 0 || header.height == 0 || header.width > MaxPixels / header.height) {
        throw PngReadError(PngReadErrorKind::Dimensions, "PNG exceeds the decoded pixel limit");
    }

    std::size_t size = 0;
    check(spng_decoded_image_size(context.get(), SPNG_FMT_RGBA8, &size));
    const auto pixels = std::size_t{header.width} * header.height;
    if (size != pixels * sizeof(Rgba)) {
        throw PngReadError(PngReadErrorKind::Dimensions, "PNG decoded byte count is inconsistent");
    }
    RgbaImage image{header.width, header.height, std::vector<Rgba>(pixels)};
    check(spng_decode_image(context.get(), image.pixels.data(), size, SPNG_FMT_RGBA8, SPNG_DECODE_TRNS));
    check(spng_decode_chunks(context.get()));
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
