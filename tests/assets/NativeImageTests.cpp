#include <array>
#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <limits>
#include <span>
#include <string_view>

#include <catch2/catch_test_macros.hpp>
#include <zlib.h>

#include "binary/ByteWriter.h"
#include "image/PngReader.h"
#include "image/ImageCompiler.h"
#include "texture/TextureBuilder.h"
#include "archive/ArchiveReader.h"
#include "texture/ImageDecoder.h"
#include "texture/ImageEncoder.h"
#include "texture/TextureStore.h"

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
    CHECK(reader.read(png(3, {0x40}, 2, 1, false, 1)).pixels ==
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
    invalid = valid;
    invalid.push_back(0);
    CHECK(errorKind(invalid) == PngReadErrorKind::Data);
    CHECK(errorKind(png(3, {0, 2})) == PngReadErrorKind::Data);
    CHECK(errorKind(png(0, {3}, 0)) == PngReadErrorKind::Dimensions);
    CHECK(errorKind(png(0, {3}, 0x7fffffff, 0x7fffffff)) == PngReadErrorKind::Dimensions);
    CHECK(errorKind(png(0, {3, 170}, 2, 1, true)) == PngReadErrorKind::Data);
}

TEST_CASE("Exact image compilation preserves opaque colors and uses native transparent index zero",
          "[native-image][compiler]") {
    using eld::image::ImageCompiler;
    const eld::image::RgbaImage source{5, 1, {{90, 40, 30, 255}, {45, 55, 65, 0},
                                             {0, 0, 0, 255}, {10, 40, 30, 255},
                                             {90, 40, 30, 255}}};
    const auto image = ImageCompiler{}.compile(source);
    CHECK(image.canvasWidth == 5);
    CHECK(image.canvasHeight == 1);
    CHECK(image.palette == std::vector<std::uint32_t>{0, 0x5a281e, 0, 0x0a281e});
    REQUIRE(image.frames.size() == 1);
    CHECK(image.frames[0] == eld::texture::NativeImageFrame{
        0, 0, 5, 1, eld::texture::PixelOrder::RowMajor, {1, 0, 2, 3, 1}});
    CHECK(ImageCompiler{}.compile(source) == image);
    const auto runtime = eld::graphics::TextureBuilder{}.build(image);
    CHECK(runtime->rgba == std::vector<std::uint8_t>{
        90, 40, 30, 255, 0, 0, 0, 0, 0, 0, 0, 255, 10, 40, 30, 255, 90, 40, 30, 255});
    CHECK(ImageCompiler{}.compile({1, 1, {{12, 30, 2, 255}}}).palette.size() == 2);
    CHECK(ImageCompiler{}.compile({1, 1, {{12, 30, 2, 0}}}).palette.size() == 1);
}

TEST_CASE("Exact image compilation rejects data beyond native dimensions, opacity and palette limits",
          "[native-image][compiler]") {
    const eld::image::ImageCompiler compiler;
    eld::image::RgbaImage image{255, 1, {}};
    for (unsigned i = 0; i < 254; ++i) {
        image.pixels.push_back({static_cast<std::uint8_t>(i), 0, 1, 255});
    }
    image.pixels.push_back({});
    CHECK(compiler.compile(image).palette.size() == 255);
    image.pixels.back() = {254, 0, 1, 255};
    CHECK_THROWS_AS(compiler.compile(image), std::invalid_argument);
    CHECK_THROWS_AS(compiler.compile({1, 1, {{0, 0, 0, 254}}}), std::invalid_argument);
    CHECK_THROWS_AS(compiler.compile({}), std::invalid_argument);
    CHECK_THROWS_AS(compiler.compile({65536, 1, {}}), std::invalid_argument);
    CHECK_THROWS_AS(compiler.compile({4096, 4096, {}}), std::invalid_argument);
    CHECK_THROWS_AS(compiler.compile({1, 2, {{}}}), std::invalid_argument);
    CHECK_THROWS_AS(compiler.compile({1, 1, {{}}}, {static_cast<eld::image::PalettePolicy>(1)}),
                    std::invalid_argument);
    CHECK(compiler.compile({65535, 1, std::vector<Rgba>(65535)}).frames.front().width == 65535);
}

TEST_CASE("Native image codec preserves layouts, offsets, transparent zero and multiple frames",
          "[native-image][codec]") {
    using namespace eld::texture;
    NativeImage image{6, 5, {0, 0x102030, 0, 0xffffff},
                      {{1, 2, 3, 2, PixelOrder::RowMajor, {1, 2, 0, 3, 0, 1}},
                       {0, 1, 2, 3, PixelOrder::ColumnMajor, {0, 1, 2, 3, 2, 1}}}};
    const auto payload = ImageEncoder{}.encode(image);
    const auto decoded = ImageDecoder{}.decode(payload.data, payload.index);
    CHECK(decoded == image);
    CHECK(ImageEncoder{}.encode(decoded) == payload);
    CHECK(ImageEncoder{}.encode(image) == payload);
    CHECK(payload.data == std::vector<std::uint8_t>{0, 0, 1, 2, 0, 3, 0, 1, 0, 1, 2, 3, 2, 1});
    const auto runtime = eld::graphics::TextureBuilder{}.build(decoded, 1);
    CHECK(Rgba::fromBytes(&runtime->rgba[(3 * 6) * 4]) == Rgba{0, 0, 0, 255});
    CHECK(Rgba::fromBytes(&runtime->rgba[(1 * 6 + 1) * 4]) == Rgba{255, 255, 255, 255});
    CHECK(Rgba::fromBytes(&runtime->rgba[(1 * 6) * 4]) == Rgba{});

    image.palette.resize(255, 0xa1b2c3);
    image.frames[0].indices[0] = 254;
    const auto largest = ImageEncoder{}.encode(image);
    CHECK(ImageDecoder{}.decode(largest.data, largest.index) == image);
    CHECK(largest.index[4] == 255);
}

TEST_CASE("Native image codecs reject malformed records and unrepresentable fields", "[native-image][codec]") {
    using namespace eld::texture;
    const ImageEncoder encoder;
    const ImageDecoder decoder;
    const NativeImage valid{1, 1, {0, 0xffffff}, {{0, 0, 1, 1, PixelOrder::RowMajor, {1}}}};
    auto invalid = valid;
    invalid.canvasWidth = 0;
    CHECK_THROWS_AS(encoder.encode(invalid), std::invalid_argument);
    invalid = valid;
    invalid.palette[0] = 1;
    CHECK_THROWS_AS(encoder.encode(invalid), std::invalid_argument);
    invalid = valid;
    invalid.palette[1] = 0x1000000;
    CHECK_THROWS_AS(encoder.encode(invalid), std::invalid_argument);
    invalid = valid;
    invalid.palette.resize(256);
    CHECK_THROWS_AS(encoder.encode(invalid), std::invalid_argument);
    invalid = valid;
    invalid.frames.clear();
    CHECK_THROWS_AS(encoder.encode(invalid), std::invalid_argument);
    invalid = valid;
    invalid.frames.front().order = static_cast<PixelOrder>(2);
    CHECK_THROWS_AS(encoder.encode(invalid), std::invalid_argument);
    invalid = valid;
    invalid.frames.front().offsetY = 1;
    CHECK_THROWS_AS(encoder.encode(invalid), std::invalid_argument);
    invalid = valid;
    invalid.frames.front().indices.front() = 2;
    CHECK_THROWS_AS(encoder.encode(invalid), std::invalid_argument);
    invalid = valid;
    invalid.frames.front().indices.clear();
    CHECK_THROWS_AS(encoder.encode(invalid), std::invalid_argument);
    invalid = {4096, 4096, {0}, {{0, 0, 4096, 4096, PixelOrder::RowMajor,
                                 std::vector<std::uint8_t>(4096 * 4096)}}};
    CHECK_THROWS_AS(encoder.encode(invalid), std::invalid_argument);

    auto payload = encoder.encode(valid);
    payload.data.push_back(1);
    CHECK_THROWS(decoder.decode(payload.data, payload.index));
    payload.data.resize(2);
    CHECK_THROWS(decoder.decode(payload.data, payload.index));
    payload = encoder.encode(valid);
    payload.data.back() = 2;
    CHECK_THROWS(decoder.decode(payload.data, payload.index));
    payload = encoder.encode(valid);
    payload.index.pop_back();
    CHECK_THROWS(decoder.decode(payload.data, payload.index));
    payload = encoder.encode(valid);
    payload.data[0] = 0xff;
    CHECK_THROWS(decoder.decode(payload.data, payload.index));
}

TEST_CASE("Every fixture texture round trips with exact native record bytes", "[native-image][codec][native-fixtures]") {
    namespace fs = std::filesystem;
    using namespace eld::texture;
    std::vector<fs::path> caches;
    if (const auto* fixtures = std::getenv("ELDORIA_REVIEW_FIXTURES")) {
        for (const auto& entry : fs::recursive_directory_iterator(fixtures)) {
            if (entry.is_regular_file() && entry.path().filename() == "main_file_cache.idx0") {
                caches.push_back(entry.path().parent_path());
            }
        }
        REQUIRE(caches.size() == 33);
    } else if (const auto* cache = std::getenv("ELDORIA_ASSET_TEST_CACHE")) {
        caches.emplace_back(cache);
    } else {
        SKIP("Set ELDORIA_REVIEW_FIXTURES to the native fixtures directory");
    }
    const ImageDecoder decoder;
    const ImageEncoder encoder;
    std::size_t total = 0;
    for (const auto& path : caches) {
        const eld::cache::Cache cache(path);
        const TextureStore store(cache);
        const auto archive = eld::archive::ArchiveReader{}.read(cache.open(eld::cache::IndexId::Config), 6);
        const auto& nativeIndex = archive.get("index.dat").payload;
        for (const auto id : store.listIds()) {
            CAPTURE(path, id);
            const auto& nativeData = archive.get(std::to_string(id) + ".dat").payload;
            const auto image = store.get(id);
            const auto encoded = encoder.encode(*image);
            CHECK(decoder.decode(encoded.data, encoded.index) == *image);
            CHECK(encoder.encode(decoder.decode(encoded.data, encoded.index)) == encoded);
            CHECK(std::ranges::equal(std::span(nativeData).subspan(2), std::span(encoded.data).subspan(2)));
            const auto offset = (std::size_t{nativeData[0]} << 8) | nativeData[1];
            REQUIRE(offset + encoded.index.size() <= nativeIndex.size());
            CHECK(std::ranges::equal(std::span(nativeIndex).subspan(offset, encoded.index.size()), encoded.index));
            ++total;
        }
    }
    if (caches.size() == 33) CHECK(total == 2161);
    std::cout << "Native image records with exact pixel and metadata bytes: " << total << '\n';
}
