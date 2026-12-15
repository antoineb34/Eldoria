#include "map/TerrainDecoder.h"

#include <cstdint>
#include <stdexcept>

#include "binary/ByteReader.h"
#include "map/TerrainHeight.h"

namespace eld::map {

namespace {

void decodeTile(
    eld::binary::ByteReader& reader,
    TerrainData& terrain,
    std::size_t plane,
    std::size_t x,
    std::size_t y,
    std::uint16_t regionId
) {
    MapTile& tile = terrain[tileIndex(plane, x, y)];
    const int lowerHeight = plane == 0 ? 0 : terrain[tileIndex(plane - 1, x, y)].height;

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

            tile.overlayId = reader.readU8();
            tile.overlayShape =
                static_cast<std::uint8_t>((opcode - 2u) / 4u);
            tile.overlayRotation =
                static_cast<std::uint8_t>((opcode - 2u) & 3u);

        } else if (opcode <= 81) {
            tile.settings = static_cast<std::uint8_t>(opcode - 49u);

        } else {
            tile.underlayId = static_cast<std::uint8_t>(opcode - 81u);
        }
    }
}

} // namespace

TerrainData TerrainDecoder::decode(
    std::span<const std::uint8_t> payload,
    std::uint16_t regionId
) const {
    eld::binary::ByteReader reader(payload);
    TerrainData terrain{};

    for (std::size_t plane = 0; plane < PlaneCount; ++plane) {
        for (std::size_t x = 0; x < RegionSize; ++x) {
            for (std::size_t y = 0; y < RegionSize; ++y) {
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
