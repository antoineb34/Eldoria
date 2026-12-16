#include "image/IndexedImageEncoder.h"

#include <algorithm>
#include <limits>
#include <stdexcept>
#include <utility>

#include "binary/ByteReader.h"
#include "binary/ByteWriter.h"
#include "image/IndexedImageDecoder.h"

namespace eld::assets::image {

IndexedImagePayloads IndexedImageEncoder::encode(const IndexedImage& image) const {
    if (image.canvasWidth == 0 || image.canvasHeight == 0) {
        throw std::invalid_argument("Native image canvas dimensions must be positive");
    }
    if (image.palette.empty() || image.palette.size() > MaxIndexedImagePaletteSize ||
        image.transparentIndex != 0 || image.palette.front() != 0 ||
        std::ranges::any_of(image.palette, [](auto rgb) { return rgb > 0xffffff; })) {
        throw std::invalid_argument("Native image requires a transparent entry zero and up to 254 opaque RGB24 colors");
    }
    constexpr std::size_t MaxFrames = std::numeric_limits<std::uint16_t>::max() + std::size_t{1};
    if (image.frames.empty() || image.frames.size() > MaxFrames) {
        throw std::invalid_argument("Native image frame count is outside the addressable range");
    }

    std::size_t dataSize = 2;
    for (const auto& frame : image.frames) {
        if (frame.width == 0 || frame.height == 0 ||
            frame.offsetX + frame.width > image.canvasWidth || frame.offsetY + frame.height > image.canvasHeight) {
            throw std::invalid_argument("Native image frame lies outside its canvas");
        }
        if (frame.order != PixelOrder::RowMajor && frame.order != PixelOrder::ColumnMajor) {
            throw std::invalid_argument("Invalid native image pixel order");
        }
        if (frame.indices.size() != std::size_t{frame.width} * frame.height ||
            frame.indices.size() > MaxIndexedImageMemberSize - dataSize) {
            throw std::invalid_argument("Native image pixel data exceeds the native member size or mismatches its frame");
        }
        if (std::ranges::any_of(frame.indices, [&](auto index) { return index >= image.palette.size(); })) {
            throw std::invalid_argument("Invalid native image palette index");
        }
        dataSize += frame.indices.size();
    }

    binary::ByteWriter data(dataSize);
    binary::ByteWriter index(5 + (image.palette.size() - 1) * 3 + image.frames.size() * 7);
    data.writeU16(0);
    index.writeU16(image.canvasWidth);
    index.writeU16(image.canvasHeight);
    index.writeU8(static_cast<std::uint8_t>(image.palette.size()));
    for (std::size_t i = 1; i < image.palette.size(); ++i) {
        index.writeU24(image.palette[i]);
    }
    for (const auto& frame : image.frames) {
        index.writeU8(frame.offsetX);
        index.writeU8(frame.offsetY);
        index.writeU16(frame.width);
        index.writeU16(frame.height);
        index.writeU8(static_cast<std::uint8_t>(frame.order));
        data.writeBytes(frame.indices);
    }
    return {data.takeData(), index.takeData()};
}

IndexedImagePayloads IndexedImageEncoder::encode(
    const IndexedImage& image,
    std::span<const std::uint8_t> sharedIndex,
    std::optional<std::span<const std::uint8_t>> previousData
) const {
    auto encoded = encode(image);
    if (sharedIndex.size() > MaxIndexedImageMemberSize) {
        throw std::length_error("Shared native image index exceeds the 24-bit member size");
    }

    std::uint16_t offset = 0;
    bool reuseOffset = false;
    if (previousData) {
        if (previousData->size() > MaxIndexedImageMemberSize) {
            throw std::length_error("Previous native image exceeds the 24-bit member size");
        }
        IndexedImageDecoder{}.decode(*previousData, sharedIndex);
        offset = binary::ByteReader(*previousData).readU16();
        const auto tail = sharedIndex.subspan(offset);
        reuseOffset = tail.size() >= encoded.index.size() &&
            std::ranges::equal(tail.first(encoded.index.size()), encoded.index);
    }

    if (reuseOffset) {
        encoded.index.assign(sharedIndex.begin(), sharedIndex.end());
    } else {
        if (sharedIndex.size() > std::numeric_limits<std::uint16_t>::max() ||
            encoded.index.size() > MaxIndexedImageMemberSize - sharedIndex.size()) {
            throw std::length_error("Shared native image index has no addressable space for new metadata");
        }
        offset = static_cast<std::uint16_t>(sharedIndex.size());
        encoded.index.insert(encoded.index.begin(), sharedIndex.begin(), sharedIndex.end());
    }

    binary::ByteWriter data(std::move(encoded.data));
    data.setU16(0, offset);
    encoded.data = data.takeData();
    return encoded;
}

}
