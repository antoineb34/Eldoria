#include "image/WebpReader.h"

#include <fstream>
#include <string_view>

#include <webp/decode.h>

#include "binary/ByteReader.h"

namespace eld::graphics {
namespace {

constexpr std::size_t MaxDecodedBytes = 256 * 1024 * 1024;
constexpr std::size_t MaxFileBytes = MaxDecodedBytes + 1024 * 1024;

std::string_view fourCC(binary::ByteReader& reader) {
    const auto bytes = reader.readSpan(4);
    return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}

std::uint32_t littleEndianSize(binary::ByteReader& reader) {
    const auto bytes = reader.readSpan(4);
    return std::uint32_t{bytes[0]} | (std::uint32_t{bytes[1]} << 8) |
           (std::uint32_t{bytes[2]} << 16) | (std::uint32_t{bytes[3]} << 24);
}

// libwebp can also decode bare VP8 streams and stop at the first image.
// A Forge raster input must contain exactly one complete still-image file.
void checkContainer(std::span<const std::uint8_t> bytes) {
    binary::ByteReader reader(bytes);
    if (!reader.canRead(12) || fourCC(reader) != "RIFF") {
        throw WebpReadError(WebpReadErrorKind::Signature, "Invalid WebP RIFF signature");
    }
    const auto size = littleEndianSize(reader);
    if (fourCC(reader) != "WEBP") {
        throw WebpReadError(WebpReadErrorKind::Signature, "Invalid WebP file type");
    }
    if (size != bytes.size() - 8) {
        throw WebpReadError(WebpReadErrorKind::Data, "WebP RIFF length does not match input size");
    }

    const auto firstChunk = reader.position();
    bool image = false;
    while (!reader.atEnd()) {
        if (!reader.canRead(8)) {
            throw WebpReadError(WebpReadErrorKind::Data, "Truncated WebP chunk header");
        }
        const auto offset = reader.position();
        const auto type = fourCC(reader);
        const auto length = littleEndianSize(reader);
        if (!reader.canRead(length)) {
            throw WebpReadError(WebpReadErrorKind::Data, "Truncated WebP chunk");
        }
        const auto data = reader.readSpan(length);
        if ((length & 1) && (reader.atEnd() || reader.readU8() != 0)) {
            throw WebpReadError(WebpReadErrorKind::Data, "Invalid WebP chunk padding");
        }
        if (type == "VP8X" && (length != 10 || offset != firstChunk)) {
            throw WebpReadError(WebpReadErrorKind::Data, "Invalid WebP extended header");
        }
        if (type == "ANIM" || type == "ANMF" || (type == "VP8X" && (data.front() & 0x02))) {
            throw WebpReadError(WebpReadErrorKind::Animation, "Animated WebP cannot be imported as a single image");
        }
        if (type == "VP8 " || type == "VP8L") {
            if (image) throw WebpReadError(WebpReadErrorKind::Data, "Multiple WebP image chunks");
            image = true;
        }
    }
    if (!image) throw WebpReadError(WebpReadErrorKind::Data, "Missing WebP image");
}

}

RgbaImage WebpReader::read(std::span<const std::uint8_t> bytes) const {
    if (bytes.size() > MaxFileBytes) {
        throw WebpReadError(WebpReadErrorKind::Data, "WebP exceeds the input size limit");
    }
    checkContainer(bytes);
    int width = 0;
    int height = 0;
    if (!WebPGetInfo(bytes.data(), bytes.size(), &width, &height)) {
        throw WebpReadError(WebpReadErrorKind::Data, "Invalid WebP image header");
    }
    constexpr auto MaxPixels = MaxDecodedBytes / sizeof(Rgba);
    if (width <= 0 || height <= 0 || static_cast<std::size_t>(width) > MaxPixels / height) {
        throw WebpReadError(WebpReadErrorKind::Dimensions, "WebP exceeds the decoded pixel limit");
    }
    RgbaImage image{static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height),
                    std::vector<Rgba>(static_cast<std::size_t>(width) * height)};
    if (!WebPDecodeRGBAInto(bytes.data(), bytes.size(), reinterpret_cast<std::uint8_t*>(image.pixels.data()),
                            image.bytes().size(), width * static_cast<int>(sizeof(Rgba)))) {
        throw WebpReadError(WebpReadErrorKind::Data, "Invalid WebP pixel stream");
    }
    return image;
}

RgbaImage WebpReader::read(const std::filesystem::path& path) const {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    const auto size = file.tellg();
    if (size < 0 || size > static_cast<std::streamoff>(MaxFileBytes)) {
        throw WebpReadError(WebpReadErrorKind::File, "Cannot read WebP file: " + path.string());
    }
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
    if (!file.seekg(0) || !file.read(reinterpret_cast<char*>(bytes.data()), size) ||
        file.peek() != std::char_traits<char>::eof()) {
        throw WebpReadError(WebpReadErrorKind::File, "Cannot read WebP file: " + path.string());
    }
    return read(bytes);
}

}
