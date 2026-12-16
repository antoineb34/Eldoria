#include "definition/floor/FloorEncoder.h"

#include <cstddef>
#include <limits>
#include <stdexcept>

#include "binary/ByteWriter.h"

namespace eld::floor {

std::vector<std::uint8_t> FloorEncoder::encode(const FloorDefinition &floor) const {
  constexpr std::uint32_t MaxRgb = 0xffffff;
  constexpr auto MaxRecordSize = std::numeric_limits<std::uint16_t>::max();
  constexpr std::uint8_t NameTerminator = 10;

  if (floor.rgb > MaxRgb || floor.secondaryRgb > MaxRgb) {
    throw std::invalid_argument("Floor RGB exceeds 24 bits");
  }
  if (floor.textureId > std::numeric_limits<std::uint8_t>::max()) {
    throw std::invalid_argument("Floor texture ID exceeds 8 bits");
  }
  if (floor.name.find(static_cast<char>(NameTerminator)) != std::string::npos) {
    throw std::invalid_argument("Floor name contains its native terminator");
  }

  // Includes each present opcode, the name delimiter and the record terminator.
  const std::size_t fixedBytes =
      1 + (floor.overlay ? 1 : 0) + (floor.rgb ? 4 : 0) +
      (floor.textureId ? 2 : 0) + (!floor.occlude ? 1 : 0) +
      (!floor.name.empty() ? 2 : 0) + (floor.secondaryRgb ? 4 : 0);
  if (floor.name.size() > MaxRecordSize - fixedBytes) {
    throw std::invalid_argument("Floor record exceeds the 16-bit index length");
  }

  eld::binary::ByteWriter writer(fixedBytes + floor.name.size());
  if (floor.overlay) {
    writer.writeU8(3);
  }
  if (floor.rgb) {
    writer.writeU8(1);
    writer.writeU24(*floor.rgb);
  }
  if (floor.textureId) {
    writer.writeU8(2);
    writer.writeU8(static_cast<std::uint8_t>(*floor.textureId));
  }
  if (!floor.occlude) {
    writer.writeU8(5);
  }
  if (!floor.name.empty()) {
    writer.writeU8(6);
    writer.writeTerminatedString(floor.name, NameTerminator);
  }
  if (floor.secondaryRgb) {
    writer.writeU8(7);
    writer.writeU24(*floor.secondaryRgb);
  }
  writer.writeU8(0);
  return writer.takeData();
}

} // namespace eld::floor
