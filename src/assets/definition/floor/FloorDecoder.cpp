#include "definition/floor/FloorDecoder.h"

#include <cstdint>
#include <span>
#include <stdexcept>

#include "binary/ByteReader.h"

namespace eld::floor {

FloorDefinition FloorDecoder::decode(std::span<const std::uint8_t> payload, eld::binary::BinaryLayout* layout) const {
  eld::binary::ByteReader reader(payload);
    if (layout) layout->clear();

    const auto opcodeName = [](std::uint8_t code) -> std::string_view {
        switch (code) {
            case 0: return "Terminator";
            case 1: return "RGB color";
            case 2: return "Texture";
            case 3: return "Overlay";
            case 5: return "Occlusion";
            case 6: return "Name";
            case 7: return "Secondary RGB";
            default: return "Native property";
        }
    };


  FloorDefinition floor;

  // Properties

  while (!reader.atEnd()) {
    const auto opcodeOffset = reader.position();
    const auto opcode = reader.readU8();

    switch (opcode) {
    case 0:
      if (!reader.atEnd()) {
        throw std::runtime_error("Invalid floor layout");
      }

      if (layout)
        layout->opcode(opcode, opcodeName(opcode),
                       opcodeOffset, reader.position());
      return floor;

    case 1:
      floor.rgb = reader.readU24();
      break;

    case 2:
      floor.textureId = reader.readU8();
      break;

    case 3:
      floor.overlay = true;
      break;

    case 5:
      floor.occlude = false;
      break;

    case 6:
      floor.name = reader.readTerminatedString(10);
      break;

    case 7:
      floor.secondaryRgb = reader.readU24();
      break;

    default:
      throw std::runtime_error("Unknown floor opcode");
    }
    if (layout)
        layout->opcode(opcode, opcodeName(opcode),
                       opcodeOffset, reader.position());
  }

  throw std::runtime_error("Floor payload is missing terminator");
}

} // namespace eld::floor
