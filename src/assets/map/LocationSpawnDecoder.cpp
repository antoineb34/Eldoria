#include "map/LocationSpawnDecoder.h"

#include <limits>
#include <stdexcept>

#include "binary/ByteReader.h"
#include "region/RegionData.h"

namespace eld::map {

namespace {

int readDelta(eld::binary::ByteReader& reader) {
  try {
    return reader.readUnsignedSmart();
  } catch (const std::out_of_range&) {
    throw std::runtime_error("Object map ended within an unsigned smart delta");
  }
}

} // namespace

std::vector<eld::region::RegionData::Location>
LocationSpawnDecoder::decode(std::span<const std::uint8_t> payload) const {
  eld::binary::ByteReader reader(payload);
  std::vector<eld::region::RegionData::Location> objects;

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
      if (packedLocation >= static_cast<int>(eld::region::RegionData::TileCount)) {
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

      objects.push_back(eld::region::RegionData::Location{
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

} // namespace eld::map
