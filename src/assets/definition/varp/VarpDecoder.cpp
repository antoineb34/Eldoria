#include "definition/varp/VarpDecoder.h"

#include <cstdint>
#include <span>
#include <stdexcept>

#include "binary/ByteReader.h"

namespace eld::varp {

VarpDefinition VarpDecoder::decode(std::span<const std::uint8_t> payload, eld::binary::BinaryLayout* layout) const {
  eld::binary::ByteReader reader(payload);
    if (layout) layout->clear();

    const auto opcodeName = [](std::uint8_t code) -> std::string_view {
        switch (code) {
            case 0: return "Terminator";
            case 1: return "Native opcode 1";
            case 2: return "Native opcode 2";
            case 3: return "Tracked flag";
            case 4: return "Persistence";
            case 5: return "Client code";
            case 6: return "Native flag 6";
            case 7: return "Native opcode 7";
            case 8: return "Active mode";
            case 10: return "Name";
            case 11: return "Active flag";
            case 12: return "Native opcode 12";
            case 13: return "Mode";
            default: return "Native property";
        }
    };


  VarpDefinition varp;

  while (!reader.atEnd()) {
    const auto opcodeOffset = reader.position();
    const auto opcode = reader.readU8();

    switch (opcode) {
    case 0:
      if (!reader.atEnd()) {
        throw std::runtime_error("Varp payload contains trailing data");
      }

      if (layout)
        layout->opcode(opcode, opcodeName(opcode),
                       opcodeOffset, reader.position());
      return varp;

    case 1:
      varp.opcode1Value = reader.readU8();
      break;

    case 2:
      varp.opcode2Value = reader.readU8();
      break;

    case 3:
      varp.tracked = true;
      break;

    case 4:
      varp.persistent = false;
      break;

    case 5:
      varp.clientCode = reader.readU16();
      break;

    case 6:
      varp.opcode6Flag = true;
      break;

    case 7:
      varp.opcode7Value = reader.readU32();
      break;

    case 8:
      varp.active = true;
      varp.mode = 1;
      break;

    case 10:
      varp.name = reader.readTerminatedString(10);
      break;

    case 11:
      varp.active = true;
      break;

    case 12:
      varp.opcode12Value = reader.readU32();
      break;

    case 13:
      varp.mode = 2;
      break;

    default:
      throw std::runtime_error("Unknown varp opcode");
    }
    if (layout)
        layout->opcode(opcode, opcodeName(opcode),
                       opcodeOffset, reader.position());
  }

  throw std::runtime_error("Varp payload is missing terminator");
}

} // namespace eld::varp
