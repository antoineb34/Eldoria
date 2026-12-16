#include "image/JpegReader.h"

#include <cstring>
#include <fstream>
#include <memory>

#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_JPEG
#define STBI_NO_STDIO
#include <stb/stb_image.h>

namespace eld::graphics {
namespace {

constexpr std::size_t MaxDecodedBytes = 256 * 1024 * 1024;
constexpr std::size_t MaxFileBytes = MaxDecodedBytes + 1024 * 1024;

}

RgbaImage JpegReader::read(std::span<const std::uint8_t> bytes) const {
    if (bytes.size() < 2 || bytes[0] != 0xff || bytes[1] != 0xd8) {
        throw JpegReadError(JpegReadErrorKind::Signature, "Invalid JPEG start marker");
    }
    if (bytes.size() < 4 || bytes.size() > MaxFileBytes ||
        bytes[bytes.size() - 2] != 0xff || bytes.back() != 0xd9) {
        throw JpegReadError(JpegReadErrorKind::Data, "JPEG size or end marker is invalid");
    }

    int width = 0;
    int height = 0;
    const auto size = static_cast<int>(bytes.size());
    if (!stbi_info_from_memory(bytes.data(), size, &width, &height, nullptr)) {
        throw JpegReadError(JpegReadErrorKind::Data, "Invalid JPEG header");
    }
    constexpr auto MaxPixels = MaxDecodedBytes / sizeof(Rgba);
    if (width <= 0 || height <= 0 || static_cast<std::size_t>(width) > MaxPixels / height) {
        throw JpegReadError(JpegReadErrorKind::Dimensions, "JPEG exceeds the decoded pixel limit");
    }

    const auto pixels = std::unique_ptr<stbi_uc, decltype(&stbi_image_free)>(
        stbi_load_from_memory(bytes.data(), size, &width, &height, nullptr, STBI_rgb_alpha), stbi_image_free);
    if (!pixels) {
        throw JpegReadError(JpegReadErrorKind::Data, "Invalid JPEG scan data");
    }
    RgbaImage image{static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height),
        std::vector<Rgba>(static_cast<std::size_t>(width) * height)};
    std::memcpy(image.pixels.data(), pixels.get(), image.bytes().size());
    return image;
}

RgbaImage JpegReader::read(const std::filesystem::path& path) const {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    const auto size = file.tellg();
    if (size < 0 || size > static_cast<std::streamoff>(MaxFileBytes)) {
        throw JpegReadError(JpegReadErrorKind::File, "Cannot read JPEG file: " + path.string());
    }
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
    if (!file.seekg(0) || !file.read(reinterpret_cast<char*>(bytes.data()), size)) {
        throw JpegReadError(JpegReadErrorKind::File, "Cannot read JPEG file: " + path.string());
    }
    return read(bytes);
}

}
