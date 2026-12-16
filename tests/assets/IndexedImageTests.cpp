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

#include "binary/ByteReader.h"
#include "binary/ByteWriter.h"
#include "image/PngReader.h"
#include "image/ImageCompiler.h"
#include "image/ImageBuilder.h"
#include "archive/ArchiveReader.h"
#include "archive/ArchiveHashes.h"
#include "font/FontDecoder.h"
#include "image/JpegReader.h"
#include "image/sprite/SpriteStore.h"
#include "image/title/TitleStore.h"
#include "sprite/SpriteBuilder.h"
#include "image/IndexedImageDecoder.h"
#include "image/IndexedImageEncoder.h"
#include "image/texture/TextureStore.h"

namespace {

using eld::binary::ByteWriter;
using eld::graphics::PngReadError;
using eld::graphics::PngReadErrorKind;
using eld::graphics::PngReader;
using eld::graphics::Rgba;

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
    using eld::graphics::ImageCompiler;
    const eld::graphics::RgbaImage source{5, 1, {{90, 40, 30, 255}, {},
                                             {0, 0, 0, 255}, {10, 40, 30, 255},
                                             {90, 40, 30, 255}}};
    const auto image = ImageCompiler{}.compile(source).image;
    CHECK(image.canvasWidth == 5);
    CHECK(image.canvasHeight == 1);
    CHECK(image.palette == std::vector<std::uint32_t>{0, 0x5a281e, 0, 0x0a281e});
    REQUIRE(image.frames.size() == 1);
    CHECK(image.frames[0] == eld::assets::image::IndexedImageFrame{
        0, 0, 5, 1, eld::assets::image::PixelOrder::RowMajor, {1, 0, 2, 3, 1}});
    CHECK(ImageCompiler{}.compile(source).image == image);
    const auto runtime = eld::graphics::ImageBuilder{}.build(image, eld::graphics::ImageBounds::Canvas);
    CHECK(runtime.pixels == std::vector<Rgba>{
        {90, 40, 30, 255}, {}, {0, 0, 0, 255}, {10, 40, 30, 255}, {90, 40, 30, 255}});
    CHECK(ImageCompiler{}.compile({1, 1, {{12, 30, 2, 255}}}).image.palette.size() == 2);
    const eld::graphics::RgbaImage hidden{1, 1, {{12, 30, 2, 0}}};
    CHECK_THROWS_AS(ImageCompiler{}.compile(hidden), eld::graphics::ImageCompileError);
    CHECK(ImageCompiler{}.compile(hidden, {.transparentRgb = eld::graphics::TransparentRgbPolicy::Discard})
              .image.palette.size() == 1);
}

TEST_CASE("Exact image compilation rejects data beyond native dimensions, opacity and palette limits",
          "[native-image][compiler]") {
    const eld::graphics::ImageCompiler compiler;
    eld::graphics::RgbaImage image{255, 1, {}};
    for (unsigned i = 0; i < 254; ++i) {
        image.pixels.push_back({static_cast<std::uint8_t>(i), 0, 1, 255});
    }
    image.pixels.push_back({});
    CHECK(compiler.compile(image).image.palette.size() == 255);
    image.pixels.back() = {254, 0, 1, 255};
    CHECK_THROWS_AS(compiler.compile(image), std::invalid_argument);
    CHECK_THROWS_AS(compiler.compile({1, 1, {{0, 0, 0, 254}}}), std::invalid_argument);
    CHECK_THROWS_AS(compiler.compile({}), std::invalid_argument);
    CHECK_THROWS_AS(compiler.compile({65536, 1, {}}), std::invalid_argument);
    CHECK_THROWS_AS(compiler.compile({4096, 4096, {}}), std::invalid_argument);
    CHECK_THROWS_AS(compiler.compile({1, 2, {{}}}), std::invalid_argument);
    CHECK_THROWS_AS(compiler.compile({1, 1, {{}}}, {static_cast<eld::graphics::PalettePolicy>(-1)}),
                    std::invalid_argument);
    CHECK(compiler.compile({65535, 1, std::vector<Rgba>(65535)}).image.frames.front().width == 65535);
}

TEST_CASE("Native image codec preserves layouts, offsets, transparent zero and multiple frames",
          "[native-image][codec]") {
    using namespace eld::assets::image;
    IndexedImage image{6, 5, {0, 0x102030, 0, 0xffffff},
                      {{1, 2, 3, 2, PixelOrder::RowMajor, {1, 2, 0, 3, 0, 1}},
                       {0, 1, 2, 3, PixelOrder::ColumnMajor, {0, 1, 2, 3, 2, 1}}}};
    const auto payload = IndexedImageEncoder{}.encode(image);
    const auto decoded = IndexedImageDecoder{}.decode(payload.data, payload.index);
    CHECK(decoded == image);
    CHECK(IndexedImageEncoder{}.encode(decoded) == payload);
    CHECK(IndexedImageEncoder{}.encode(image) == payload);
    CHECK(payload.data == std::vector<std::uint8_t>{0, 0, 1, 2, 0, 3, 0, 1, 0, 1, 2, 3, 2, 1});
    const auto runtime = eld::graphics::ImageBuilder{}.build(decoded, eld::graphics::ImageBounds::Canvas, 1);
    CHECK(runtime.pixels[3 * 6] == Rgba{0, 0, 0, 255});
    CHECK(runtime.pixels[1 * 6 + 1] == Rgba{255, 255, 255, 255});
    CHECK(runtime.pixels[1 * 6] == Rgba{});

    image.palette.resize(255, 0xa1b2c3);
    image.frames[0].indices[0] = 254;
    const auto largest = IndexedImageEncoder{}.encode(image);
    CHECK(IndexedImageDecoder{}.decode(largest.data, largest.index) == image);
    CHECK(largest.index[4] == 255);
}

TEST_CASE("Shared-index encoding appends metadata or reuses the previous offset without overwriting",
          "[native-image][codec]") {
    using namespace eld::assets::image;
    const IndexedImageEncoder encoder;
    const IndexedImageDecoder decoder;
    const IndexedImage first{4, 3, {0, 0x123456, 0x112233},
        {{0, 0, 2, 2, PixelOrder::RowMajor, {1, 2, 0, 1}}}};
    const IndexedImage original{4, 3, first.palette,
        {{1, 0, 2, 2, PixelOrder::RowMajor, {1, 2, 0, 1}},
         {0, 1, 2, 2, PixelOrder::ColumnMajor, {2, 1, 1, 0}}}};
    const auto initial = encoder.encode(first);
    CHECK(encoder.encode(first, {}) == initial);
    const auto standalone = encoder.encode(original);
    const auto published = encoder.encode(original, initial.index);
    CHECK(eld::binary::ByteReader(published.data).readU16() == initial.index.size());
    REQUIRE(published.index.size() == initial.index.size() + standalone.index.size());
    CHECK(std::ranges::equal(std::span(published.index).last(standalone.index.size()), standalone.index));
    CHECK(decoder.decode(published.data, published.index) == original);

    // Another native record can share the offset, even with different pixel indices.
    auto sibling = original;
    sibling.frames.back().indices.front() = 0;
    const auto shared = encoder.encode(sibling, published.index, published.data);
    REQUIRE(shared.index == published.index);
    CHECK(eld::binary::ByteReader(shared.data).readU16() == initial.index.size());

    auto edited = original;
    bool changedMetadata = true;
    SECTION("pixel-only edits reuse a nonzero metadata offset") {
        edited.frames.front().indices.front() = 0;
        changedMetadata = false;
    }
    SECTION("palette changes append new metadata") {
        edited.palette[1] = 0xffaa00;
    }
    SECTION("frame offsets and pixel order changes append new metadata") {
        edited.frames.back().offsetX = 2;
        edited.frames.back().order = PixelOrder::RowMajor;
    }
    const auto encoded = encoder.encode(edited, published.index, published.data);
    REQUIRE(encoded.index.size() >= published.index.size());
    CHECK(std::ranges::equal(std::span(encoded.index).first(published.index.size()), published.index));
    CHECK((encoded.index != published.index) == changedMetadata);
    CHECK(eld::binary::ByteReader(encoded.data).readU16() ==
          (changedMetadata ? published.index.size() : initial.index.size()));
    CHECK(decoder.decode(encoded.data, encoded.index) == edited);
    CHECK(decoder.decode(initial.data, encoded.index) == first);
    CHECK(decoder.decode(published.data, encoded.index) == original);
    CHECK(decoder.decode(shared.data, encoded.index) == sibling);
    CHECK(encoder.encode(edited, encoded.index, encoded.data) == encoded);
}

TEST_CASE("Shared-index encoding checks offset and member limits and validates the previous record",
          "[native-image][codec]") {
    using namespace eld::assets::image;
    const IndexedImageEncoder encoder;
    const IndexedImageDecoder decoder;
    const IndexedImage image{1, 1, {0, 0x123456}, {{0, 0, 1, 1, PixelOrder::RowMajor, {1}}}};
    constexpr auto MaxOffset = std::numeric_limits<std::uint16_t>::max();
    const std::vector<std::uint8_t> prefix(MaxOffset, 0x7a);
    const auto last = encoder.encode(image, prefix);
    CHECK(eld::binary::ByteReader(last.data).readU16() == MaxOffset);
    REQUIRE(last.index.size() > MaxOffset);
    CHECK(std::ranges::equal(std::span(last.index).first(MaxOffset), prefix));
    CHECK(decoder.decode(last.data, last.index) == image);
    CHECK_THROWS_AS(encoder.encode(image, last.index), std::length_error);

    auto edited = image;
    edited.frames.front().indices.front() = 0;
    const auto reused = encoder.encode(edited, last.index, last.data);
    CHECK(reused.index == last.index);
    CHECK(eld::binary::ByteReader(reused.data).readU16() == MaxOffset);
    CHECK(decoder.decode(reused.data, reused.index) == edited);
    edited.palette[1] = 0xffaa00;
    CHECK_THROWS_AS(encoder.encode(edited, last.index, last.data), std::length_error);

    auto fullIndex = last.index;
    fullIndex.resize(MaxIndexedImageMemberSize);
    CHECK(encoder.encode(image, fullIndex, last.data).index.size() == MaxIndexedImageMemberSize);
    fullIndex.push_back(0);
    CHECK_THROWS_AS(encoder.encode(image, fullIndex), std::length_error);
    CHECK_THROWS_AS(encoder.encode(image, fullIndex, last.data), std::length_error);

    const auto standalone = encoder.encode(image);
    CHECK_THROWS(encoder.encode(image, standalone.index, std::span(standalone.data).first(1)));
    CHECK_THROWS(encoder.encode(image, standalone.index, std::span(standalone.data).first(2)));
    CHECK_THROWS(encoder.encode(image, standalone.index, last.data));
    auto invalid = standalone.data;
    invalid.back() = 2;
    CHECK_THROWS(encoder.encode(image, standalone.index, invalid));
}

TEST_CASE("Native image codecs reject malformed records and unrepresentable fields", "[native-image][codec]") {
    using namespace eld::assets::image;
    const IndexedImageEncoder encoder;
    const IndexedImageDecoder decoder;
    const IndexedImage valid{1, 1, {0, 0xffffff}, {{0, 0, 1, 1, PixelOrder::RowMajor, {1}}}};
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
    using namespace eld::assets::image;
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
    const IndexedImageDecoder decoder;
    const IndexedImageEncoder encoder;
    std::size_t total = 0;
    for (const auto& path : caches) {
        const eld::cache::Cache cache(path);
        const TextureStore store(cache);
        const auto archive = eld::archive::ArchiveReader{}.read(cache.open(eld::cache::IndexId::Config), 6);
        const auto& nativeIndex = archive.get("index.dat").payload;
        for (const auto id : store.listIds()) {
            CAPTURE(path, id);
            const auto& nativeData = archive.get(std::to_string(id) + ".dat").payload;
            const auto image = store.read(id);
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

TEST_CASE("Title raster and every indexed sprite frame preserve their native semantics", "[native-image][sprites][title]") {
    namespace fs = std::filesystem;
    using namespace eld::assets::image;
    std::vector<fs::path> caches;
    if (const auto* root = std::getenv("ELDORIA_REVIEW_FIXTURES")) {
        for (const auto& entry : fs::recursive_directory_iterator(root)) {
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

    const IndexedImageEncoder encoder;
    const IndexedImageDecoder decoder;
    const eld::graphics::SpriteBuilder sprites;
    std::size_t groupCount = 0;
    std::size_t frameCount = 0;
    std::size_t glyphCount = 0;
    for (const auto& path : caches) {
        CAPTURE(path);
        const eld::cache::Cache cache(path);
        const auto config = cache.open(eld::cache::IndexId::Config);
        const TitleStore title(cache);
        const auto jpegOwner = title.jpegBytes();
        const auto jpeg = std::span(*jpegOwner);
        REQUIRE(jpeg.size() >= 4);
        CHECK(jpeg[0] == 0xff);
        CHECK(jpeg[1] == 0xd8);
        const auto raster = eld::graphics::JpegReader{}.read(jpeg);
        CHECK(raster.width == 383);
        CHECK(raster.height == 503);
        CHECK(raster.pixels.size() == std::size_t{raster.width} * raster.height);
        CHECK(std::ranges::all_of(raster.pixels, [](Rgba pixel) { return pixel.alpha == 255; }));
        CHECK_THROWS_AS(eld::graphics::JpegReader{}.read(jpeg.first(jpeg.size() - 1)), eld::graphics::JpegReadError);

        for (auto category : {SpriteArchive::Title, SpriteArchive::Media}) {
            const SpriteStore store(cache, category);
            const auto original = eld::archive::ArchiveReader{}.read(config, static_cast<std::uint16_t>(category));
            const auto& index = original.get("index.dat").payload;
            for (const auto& member : original.list()) {
                if (member.nameHash == eld::archive::hashName("index.dat")) {
                    continue;
                }
                const auto name = eld::archive::findName(member.nameHash).value_or("");
                const auto group = store.find(member.id);
                if (category == SpriteArchive::Title && (name == "title.dat" || name.ends_with("_full.dat"))) {
                    CHECK_FALSE(group);
                    if (name.ends_with("_full.dat")) {
                        const auto font = eld::font::FontDecoder{}.decode(member.payload, index);
                        CHECK(font.glyphs.size() == 256);
                        glyphCount += font.glyphs.size();
                    }
                    continue;
                }
                CAPTURE(member.id, member.nameHash);
                REQUIRE(group);
                const auto encoded = encoder.encode(group->indexed);
                const SpriteGroup rebuilt{decoder.decode(encoded.data, encoded.index)};
                CHECK(rebuilt == *group);
                CHECK(encoder.encode(rebuilt.indexed) == encoded);
                CHECK(std::ranges::equal(std::span(member.payload).subspan(2), std::span(encoded.data).subspan(2)));
                const auto offset = (std::size_t{member.payload[0]} << 8) | member.payload[1];
                REQUIRE(offset + encoded.index.size() <= index.size());
                CHECK(std::ranges::equal(std::span(index).subspan(offset, encoded.index.size()), encoded.index));
                for (const auto frame : store.listFrameIds(member.id)) {
                    CHECK(sprites.build(*group, frame) == sprites.build(rebuilt, frame));
                    ++frameCount;
                }
                ++groupCount;
            }
        }
    }
    if (caches.size() == 33) {
        CHECK(groupCount == 1914);
        CHECK(frameCount == 19536);
        CHECK(glyphCount == 33792);
    }
    std::cout << groupCount << " sprite groups, " << frameCount << " frames, "
              << caches.size() << " title JPEGs and " << glyphCount << " bitmap glyphs\n";
}

TEST_CASE("JPEG reader and compiler reject malformed or unrepresentable inputs with categories", "[native-image][title]") {
    using namespace eld::graphics;
    const auto jpegKind = [](std::span<const std::uint8_t> bytes) {
        try {
            JpegReader{}.read(bytes);
        } catch (const JpegReadError& error) {
            return error.kind();
        }
        FAIL("Invalid JPEG unexpectedly decoded");
    };
    const std::array<std::uint8_t, 4> invalidHeader{0xff, 0xd8, 0xff, 0xd9};
    CHECK(jpegKind(invalidHeader) == JpegReadErrorKind::Data);
    CHECK(jpegKind(png(2, {0, 0, 0, 0, 0, 0})) == JpegReadErrorKind::Signature);

    const auto compileKind = [](const RgbaImage& source) {
        try {
            ImageCompiler{}.compile(source).image;
        } catch (const ImageCompileError& error) {
            return error.kind();
        }
        FAIL("Unrepresentable image unexpectedly compiled");
    };
    CHECK(compileKind({}) == ImageCompileErrorKind::Dimensions);
    CHECK(compileKind({1, 2, {{}}}) == ImageCompileErrorKind::PixelCount);
    CHECK(compileKind({1, 1, {{0, 0, 0, 1}}}) == ImageCompileErrorKind::Alpha);
    CHECK(compileKind({1, 1, {{1, 0, 0, 0}}}) == ImageCompileErrorKind::TransparentRgb);
}
