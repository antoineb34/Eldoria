#include <array>
#include <limits>
#include <span>
#include <string_view>

#include <catch2/catch_test_macros.hpp>
#include <zlib.h>

#include "binary/ByteWriter.h"
#include "image/PngReader.h"

namespace {

using eld::binary::ByteWriter;
using eld::image::PngReadError;
using eld::image::PngReadErrorKind;
using eld::image::PngReader;
using eld::image::Rgba;

void chunk(ByteWriter& output, std::string_view name, std::span<const std::uint8_t> bytes) {
    output.writeU32(static_cast<std::uint32_t>(bytes.size()));
    const auto type = reinterpret_cast<const std::uint8_t*>(name.data());
    output.writeBytes({type, name.size()});
    output.writeBytes(bytes);
    const auto crc = crc32(crc32(0, type, name.size()), bytes.data(), bytes.size());
    output.writeU32(bytes.empty() ? crc32(0, type, name.size()) : crc);
}

std::vector<std::uint8_t> png(std::uint8_t type, std::vector<std::uint8_t> row,
                              std::uint32_t width = 2, std::uint32_t height = 1,
                              bool invalidDeflate = false, std::uint8_t depth = 8) {
    ByteWriter output;
    const std::array<std::uint8_t, 8> signature{137, 80, 78, 71, 13, 10, 26, 10};
    output.writeBytes(signature);
    ByteWriter header;
    header.writeU32(width);
    header.writeU32(height);
    header.writeU8(depth);
    header.writeU8(type);
    header.writeU8(0);
    header.writeU8(0);
    header.writeU8(0);
    chunk(output, "IHDR", header.data());
    if (type == 3) {
        const std::array<std::uint8_t, 6> palette{40, 50, 60, 70, 80, 90};
        const std::array<std::uint8_t, 2> alpha{0, 255};
        chunk(output, "PLTE", palette);
        chunk(output, "tRNS", alpha);
    }
    row.insert(row.begin(), 0);
    uLongf compressedSize = compressBound(row.size());
    std::vector<std::uint8_t> compressed(compressedSize);
    REQUIRE(compress(compressed.data(), &compressedSize, row.data(), row.size()) == Z_OK);
    compressed.resize(compressedSize);
    if (invalidDeflate) compressed[0] = 0;
    chunk(output, "IDAT", compressed);
    chunk(output, "IEND", {});
    return output.data();
}

PngReadErrorKind errorKind(const std::vector<std::uint8_t>& bytes) {
    try {
        PngReader{}.read(bytes);
    } catch (const PngReadError& error) {
        return error.kind();
    }
    FAIL("PNG unexpectedly decoded");
}

}

TEST_CASE("PNG normalizes native color types while retaining exact RGBA8 alpha", "[native-image][png]") {
    const PngReader reader;
    const auto rgba = reader.read(png(6, {1, 2, 3, 0, 4, 5, 6, 137}));
    CHECK(rgba.width == 2);
    CHECK(rgba.height == 1);
    CHECK(rgba.pixels == std::vector<Rgba>{{1, 2, 3, 0}, {4, 5, 6, 137}});
    CHECK(reader.read(png(2, {1, 2, 3, 4, 5, 6})).pixels ==
          std::vector<Rgba>{{1, 2, 3, 255}, {4, 5, 6, 255}});
    CHECK(reader.read(png(0, {3, 170})).pixels ==
          std::vector<Rgba>{{3, 3, 3, 255}, {170, 170, 170, 255}});
    CHECK(reader.read(png(4, {3, 1, 170, 0})).pixels ==
          std::vector<Rgba>{{3, 3, 3, 1}, {170, 170, 170, 0}});
    CHECK(reader.read(png(3, {0, 1})).pixels ==
          std::vector<Rgba>{{40, 50, 60, 0}, {70, 80, 90, 255}});
    CHECK(reader.read(png(6, {0x12, 0x34, 0xab, 0xcd, 1, 2, 0x91, 0x82}, 1, 1, false, 16)).pixels ==
          std::vector<Rgba>{{0x12, 0xab, 1, 0x91}});
}

TEST_CASE("PNG rejects malformed headers, chunks and streams before returning pixels", "[native-image][png]") {
    auto valid = png(0, {3, 170});
    auto invalid = valid;
    invalid[0] = 0;
    CHECK(errorKind(invalid) == PngReadErrorKind::Signature);
    invalid = valid;
    invalid.resize(invalid.size() - 6);
    CHECK(errorKind(invalid) == PngReadErrorKind::Data);
    invalid = valid;
    invalid[invalid.size() - 1] ^= 1;
    CHECK(errorKind(invalid) == PngReadErrorKind::Data);
    CHECK(errorKind(png(0, {3}, 0)) == PngReadErrorKind::Dimensions);
    CHECK(errorKind(png(0, {3}, 0x7fffffff, 0x7fffffff)) == PngReadErrorKind::Dimensions);
    CHECK(errorKind(png(0, {3, 170}, 2, 1, true)) == PngReadErrorKind::Data);
}
