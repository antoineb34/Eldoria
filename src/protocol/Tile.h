#pragma once

#include <cstdint>

#include "binary/ByteReader.h"
#include "binary/ByteWriter.h"

namespace eld::protocol
{
    struct Tile
    {
        std::uint16_t x = 0;
        std::uint16_t y = 0;
        std::uint8_t plane = 0;

        bool operator==(const Tile&) const = default;
    };

    inline Tile readTile(eld::binary::ByteReader& reader)
    {
        return {reader.readU16(), reader.readU16(), reader.readU8()};
    }

    inline void writeTile(eld::binary::ByteWriter& writer, const Tile& tile)
    {
        writer.writeU16(tile.x);
        writer.writeU16(tile.y);
        writer.writeU8(tile.plane);
    }
}
