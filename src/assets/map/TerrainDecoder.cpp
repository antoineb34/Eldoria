#include "map/TerrainDecoder.h"

#include <cstdint>
#include <stdexcept>

#include "binary/ByteReader.h"
#include "map/TerrainHeight.h"

namespace eld::map {

namespace {

void decodeTile(
    eld::binary::ByteReader& reader,
    eld::region::RegionData& terrain,
    std::size_t plane,
    int x,
    int y,
    std::uint16_t regionId
) {
    eld::region::RegionData::Tile& tile = terrain.tile(plane, {x, y});
    const int lowerHeight = plane == 0 ? 0 : terrain.tile(plane - 1, {x, y}).height;

    while (true) {
        if (reader.atEnd()) {
            throw std::runtime_error(
                "Terrain data ended in the middle of a tile"
            );
        }

        const std::uint8_t opcode = reader.readU8();

        if (opcode == 0) {
            tile.height = plane == 0
                ? detail::generatedTerrainHeight(regionId, x, y)
                : lowerHeight - detail::DefaultPlaneStep;
            return;
        }

        if (opcode == 1) {
            if (reader.atEnd()) {
                throw std::runtime_error(
                    "Explicit terrain height is missing its value"
                );
            }

            const auto step = reader.readU8();
            tile.height = lowerHeight - (step == 1 ? 0 : step) * detail::HeightScale;
            return;
        }

        if (opcode <= 49) {
            if (reader.atEnd()) {
                throw std::runtime_error(
                    "Terrain overlay opcode is missing its floor id"
                );
            }

            tile.overlay = reader.readU8();
            tile.shape =
                static_cast<std::uint8_t>((opcode - 2u) / 4u);
            tile.rotation =
                static_cast<std::uint8_t>((opcode - 2u) & 3u);

        } else if (opcode <= 81) {
            tile.flags = static_cast<std::uint8_t>(opcode - 49u);

        } else {
            tile.underlay = static_cast<std::uint8_t>(opcode - 81u);
        }
    }
}

} // namespace

eld::region::RegionData TerrainDecoder::decode(
    std::span<const std::uint8_t> payload,
    std::uint16_t regionId
) const {
    eld::binary::ByteReader reader(payload);
    eld::region::RegionData terrain{.id = regionId};

    for (std::size_t plane = 0; plane < eld::region::RegionData::LevelCount; ++plane) {
        for (int x = 0; x < eld::region::RegionData::Size; ++x) {
            for (int y = 0; y < eld::region::RegionData::Size; ++y) {
                decodeTile(
                    reader,
                    terrain,
                    plane,
                    x,
                    y,
                    regionId
                );
            }
        }
    }

    if (!reader.atEnd()) {
        throw std::runtime_error(
            "Terrain decoder left trailing bytes"
        );
    }

    return terrain;
}

}
