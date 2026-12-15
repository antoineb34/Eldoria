#include "map/LocationSpawnEncoder.h"

#include <stdexcept>

#include "binary/ByteWriter.h"

namespace eld::map {

using eld::region::RegionData;

std::vector<std::uint8_t>
LocationSpawnEncoder::encode(const std::vector<RegionData::Location>& spawns) const {
  constexpr int MaxSmartDelta = 32767;
  static_assert(RegionData::TileCount <= MaxSmartDelta);

  eld::binary::ByteWriter writer;
  int objectId = -1;
  int packedLocation = 0;

  for (const auto& spawn : spawns) {
    if (spawn.level >= RegionData::LevelCount ||
        spawn.position.x < 0 || spawn.position.x >= RegionData::Size ||
        spawn.position.y < 0 || spawn.position.y >= RegionData::Size ||
        spawn.shape > 63 || spawn.rotation > 3) {
      throw std::invalid_argument("Object placement is outside the classic map range");
    }

    if (spawn.definitionId != objectId) {
      const int idDelta = spawn.definitionId - objectId;
      if (idDelta < 1 || idDelta > MaxSmartDelta) {
        throw std::invalid_argument("Object-id delta must be in [1, 32767]");
      }
      if (objectId >= 0) {
        writer.writeU8(0);
      }
      writer.writeUnsignedSmart(idDelta);
      objectId = spawn.definitionId;
      packedLocation = 0;
    }

    const int next = (spawn.level << 12) | (spawn.position.x << 6) | spawn.position.y;
    if (next < packedLocation) {
      throw std::invalid_argument("Object positions must be in native order within each ID");
    }
    writer.writeUnsignedSmart(next - packedLocation + 1);
    writer.writeU8(static_cast<std::uint8_t>((spawn.shape << 2) | spawn.rotation));
    packedLocation = next;
  }

  if (objectId >= 0) {
    writer.writeU8(0);
  }
  writer.writeU8(0);
  return writer.takeData();
}

} // namespace eld::map
