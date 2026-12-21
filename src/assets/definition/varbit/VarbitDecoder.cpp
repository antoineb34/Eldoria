#include "definition/varbit/VarbitDecoder.h"

#include <cstdint>
#include <span>
#include <stdexcept>

#include "binary/ByteReader.h"

namespace eld::varbit {

VarbitDefinition VarbitDecoder::decode(std::span<const std::uint8_t> payload, eld::binary::BinaryLayout* layout) const {
  eld::binary::ByteReader reader(payload);
    if (layout) layout->clear();

    const auto opcodeName = [](std::uint8_t code) -> std::string_view {
        switch (code) {
            case 0: return "Terminator";
            case 1: return "Variable and bit range";
            case 2: return "Tracked flag";
            case 3: return "Native opcode 3";
            case 4: return "Native opcode 4";
            case 10: return "Name";
            default: return "Native property";
        }
    };


  VarbitDefinition varbit;

  while (!reader.atEnd()) {
    const auto opcodeOffset = reader.position();
    const auto opcode = reader.readU8();

    switch (opcode) {
    case 0:
      if (!reader.atEnd()) {
        throw std::runtime_error("Varbit payload contains trailing data");
      }

      if (layout)
        layout->opcode(opcode, opcodeName(opcode),
                       opcodeOffset, reader.position());
      return varbit;

    case 1: {
      auto begin = reader.position();
      varbit.varpId = reader.readU16();
      if (layout) layout->field("varpId",begin,reader.position());

      begin = reader.position();
      varbit.leastSignificantBit = reader.readU8();
      if (layout) layout->field("leastSignificantBit",begin,reader.position());

      begin = reader.position();
      varbit.mostSignificantBit = reader.readU8();
      if (layout) layout->field("mostSignificantBit",begin,reader.position());
      break;
    }

    case 2:
      varbit.tracked = true;
      break;

    case 3:
      varbit.opcode3Value = reader.readU32();
      break;

    case 4:
      varbit.opcode4Value = reader.readU32();
      break;

    case 10:
      varbit.name = reader.readTerminatedString(10);
      break;

    default:
      throw std::runtime_error("Unknown varbit opcode");
    }
    if (layout)
        layout->opcode(opcode, opcodeName(opcode),
                       opcodeOffset, reader.position());
  }

  throw std::runtime_error("Varbit payload is missing terminator");
}

} // namespace eld::varbit
