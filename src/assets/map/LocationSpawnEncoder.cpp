#include "map/LocationSpawnEncoder.h"

#include <stdexcept>

#include "binary/ByteWriter.h"
#include "map/MapTile.h"

namespace eld::map {

std::vector<std::uint8_t>
LocationSpawnEncoder::encode(const MapLocationData& spawns) const {
  constexpr int MaxSmartDelta = 32767;
  static_assert(RegionTileCount <= MaxSmartDelta);

  eld::binary::ByteWriter writer;
  int objectId = -1;
  int packedLocation = 0;

  for (const auto& spawn : spawns) {
    if (spawn.plane >= PlaneCount || spawn.x >= RegionSize ||
        spawn.y >= RegionSize || spawn.type > 63 || spawn.rotation > 3) {
      throw std::invalid_argument("Object placement is outside the classic map range");
    }

    if (spawn.id != objectId) {
      const int idDelta = spawn.id - objectId;
      if (idDelta < 1 || idDelta > MaxSmartDelta) {
        throw std::invalid_argument("Object-id delta must be in [1, 32767]");
      }
      if (objectId >= 0) {
        writer.writeU8(0);
      }
      writer.writeUnsignedSmart(idDelta);
      objectId = spawn.id;
      packedLocation = 0;
    }

    const int next = (spawn.plane << 12) | (spawn.x << 6) | spawn.y;
    if (next < packedLocation) {
      throw std::invalid_argument("Object positions must be in native order within each ID");
    }
    writer.writeUnsignedSmart(next - packedLocation + 1);
    writer.writeU8(static_cast<std::uint8_t>((spawn.type << 2) | spawn.rotation));
    packedLocation = next;
  }

  if (objectId >= 0) {
    writer.writeU8(0);
  }
  writer.writeU8(0);
  return writer.takeData();
}

} // namespace eld::map
