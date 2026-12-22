#include "image/IndexedImageDecoder.h"

#include <algorithm>
#include <limits>
#include <stdexcept>
#include <utility>

#include "binary/ByteReader.h"

namespace eld::assets::image {

IndexedImage IndexedImageDecoder::decode(std::span<const std::uint8_t> dataPayload,
                                 std::span<const std::uint8_t> indexPayload,
                                 binary::BinaryLayout* dataLayout,
                                 binary::BinaryLayout* indexLayout) const {
    eld::binary::ByteReader data(dataPayload);
    eld::binary::ByteReader index(indexPayload);
    if (dataLayout) dataLayout->clear();
    if (indexLayout) indexLayout->clear();
    index.setPosition(data.readU16());
    if (dataLayout) dataLayout->add("Index metadata offset",0,data.position());
    if (indexLayout) indexLayout->add("Other shared index metadata",0,index.position());
    const auto start=index.position();

    IndexedImage image;
    image.canvasWidth = index.readU16();
    image.canvasHeight = index.readU16();
    const auto paletteSize = index.readU8();
    if (indexLayout) {
        indexLayout->add("Canvas width",start,2);
        indexLayout->add("Canvas height",start+2,2);
        indexLayout->add("Palette count",start+4,1);
    }
    if (image.canvasWidth == 0 || image.canvasHeight == 0 || paletteSize == 0) {
        throw std::runtime_error("Native image has an empty canvas or palette");
    }
    image.palette.resize(paletteSize);
    for (std::size_t i = 1; i < image.palette.size(); ++i) {
        const auto offset=index.position();
        image.palette[i] = index.readU24();
        if (indexLayout) indexLayout->add("Palette "+std::to_string(i),offset,index.position()-offset);
    }

    while (!data.atEnd()) {
        if (image.frames.size() > std::numeric_limits<std::uint16_t>::max()) {
            throw std::runtime_error("Native image contains too many frames");
        }
        IndexedImageFrame frame;
        const auto header=index.position();
        const auto pixels=data.position();
        const auto label="Frame "+std::to_string(image.frames.size())+" ";
        frame.offsetX = index.readU8();
        frame.offsetY = index.readU8();
        frame.width = index.readU16();
        frame.height = index.readU16();
        const auto order = index.readU8();
        if (order > static_cast<std::uint8_t>(PixelOrder::ColumnMajor)) {
            throw std::runtime_error("Invalid native image pixel order");
        }
        frame.order = static_cast<PixelOrder>(order);
        if (frame.width == 0 || frame.height == 0 ||
            frame.offsetX + frame.width > image.canvasWidth ||
            frame.offsetY + frame.height > image.canvasHeight) {
            throw std::runtime_error("Native image frame lies outside its canvas");
        }
        frame.indices = data.readBytes(std::size_t{frame.width} * frame.height);
        if (std::ranges::any_of(frame.indices, [&](auto pixel) { return pixel >= paletteSize; })) {
            throw std::runtime_error("Invalid native image palette index");
        }
        if (indexLayout) {
            indexLayout->add(label+"offset X",header,1);
            indexLayout->add(label+"offset Y",header+1,1);
            indexLayout->add(label+"width",header+2,2);
            indexLayout->add(label+"height",header+4,2);
            indexLayout->add(label+"pixel order",header+6,1);
        }
        if (dataLayout) dataLayout->add(label+"palette indices",pixels,data.position()-pixels);
        image.frames.push_back(std::move(frame));
    }
    if (image.frames.empty()) {
        throw std::runtime_error("Native image contains no frames");
    }
    if (indexLayout) indexLayout->add("Other shared index metadata",index.position(),index.remaining());
    return image;
}

}
