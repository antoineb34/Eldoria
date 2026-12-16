#include "RegionDecoder.h"

#include <exception>
#include <stdexcept>
#include <string>

#include <limits>

#include "binary/ByteReader.h"
#include "region/TerrainHeight.h"

namespace eld::assets::region {
namespace {

void decodeTile(
    eld::binary::ByteReader& reader,
    Region& terrain,
    std::size_t plane,
    int x,
    int y,
    std::uint16_t regionId
) {
    Region::Tile& tile = terrain.tile(plane, {x, y});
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
                ? generatedTerrainHeight(regionId, x, y)
                : lowerHeight - DefaultPlaneStep;
            return;
        }

        if (opcode == 1) {
            if (reader.atEnd()) {
                throw std::runtime_error(
                    "Explicit terrain height is missing its value"
                );
            }

            const auto step = reader.readU8();
            tile.height = lowerHeight - (step == 1 ? 0 : step) * HeightScale;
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

int readDelta(eld::binary::ByteReader& reader) {
  try {
    return reader.readUnsignedSmart();
  } catch (const std::out_of_range&) {
    throw std::runtime_error("Object map ended within an unsigned smart delta");
  }
}

std::vector<Region::Location>
decodeLocations(std::span<const std::uint8_t> payload) {
  eld::binary::ByteReader reader(payload);
  std::vector<Region::Location> objects;

  int objectId = -1;

  while (true) {
    if (reader.atEnd()) {
      throw std::runtime_error(
          "Object map ended before the object-id terminator");
    }

    const int idDelta = readDelta(reader);
    if (idDelta == 0) {
      break;
    }

    objectId += idDelta;
    if (objectId > std::numeric_limits<std::uint16_t>::max()) {
      throw std::runtime_error("Object ID is outside the classic map range");
    }

    int packedLocation = 0;

    while (true) {
      if (reader.atEnd()) {
        throw std::runtime_error(
            "Object map ended before the placement terminator");
      }

      const int locationDelta = readDelta(reader);
      if (locationDelta == 0) {
        break;
      }

      packedLocation += locationDelta - 1;
      if (packedLocation >= static_cast<int>(Region::TileCount)) {
        throw std::runtime_error("Packed object position is outside the classic map range");
      }

      if (reader.atEnd()) {
        throw std::runtime_error(
            "Object placement is missing its attributes byte");
      }

      const std::uint8_t attributes = reader.readU8();
      const int plane = packedLocation >> 12;
      const int x = (packedLocation >> 6) & 63;
      const int y = packedLocation & 63;
      const int type = attributes >> 2;
      const int rotation = attributes & 3;

      objects.push_back(Region::Location{
          static_cast<std::uint16_t>(objectId),
          static_cast<std::uint8_t>(plane), {x, y}, static_cast<std::uint8_t>(type),
          static_cast<std::uint8_t>(rotation)});
    }
  }

  if (!reader.atEnd()) {
    throw std::runtime_error("Object decoder left trailing bytes");
  }

  return objects;
}

}

Region RegionDecoder::decodeTerrain(
    std::span<const std::uint8_t> payload,
    std::uint16_t regionId
) {
    eld::binary::ByteReader reader(payload);
    Region terrain{.id = regionId};

    for (std::size_t plane = 0; plane < Region::LevelCount; ++plane) {
        for (int x = 0; x < Region::Size; ++x) {
            for (int y = 0; y < Region::Size; ++y) {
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


Region RegionDecoder::decode(std::uint16_t id,
                                 std::span<const std::uint8_t> terrain,
                                 std::span<const std::uint8_t> locations) const {
    auto region = [&] {
        try {
            return decodeTerrain(terrain, id);
        } catch (const std::exception& error) {
            throw std::runtime_error("Failed to decode terrain for region " +
                                     std::to_string(id) + ": " + error.what());
        }
    }();

    try {
        region.locations = decodeLocations(locations);
    } catch (const std::exception& error) {
        throw std::runtime_error("Failed to decode locations for region " +
                                 std::to_string(id) + ": " + error.what());
    }
    return region;
}

}
