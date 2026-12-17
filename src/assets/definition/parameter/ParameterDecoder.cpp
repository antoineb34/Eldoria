#include "definition/parameter/ParameterDecoder.h"

#include <cstdint>
#include <span>
#include <stdexcept>

#include "binary/ByteReader.h"

namespace eld::parameter {

ParameterDefinition
ParameterDecoder::decode(std::span<const std::uint8_t> payload, eld::binary::BinaryLayout* layout) const {
  eld::binary::ByteReader reader(payload);
    if (layout) layout->clear();

    const auto opcodeName = [](std::uint8_t code) -> std::string_view {
        switch (code) {
            case 0: return "Terminator";
            case 1: return "Type";
            case 2: return "Default integer";
            case 4: return "Auto-disable flag";
            case 5: return "Default string";
            default: return "Native property";
        }
    };


  ParameterDefinition parameter;

  while (!reader.atEnd()) {
    const auto opcodeOffset = reader.position();
    const auto opcode = reader.readU8();

    switch (opcode) {
    case 0:
      if (!reader.atEnd()) {
        throw std::runtime_error("Parameter payload contains trailing data");
      }

      if (layout)
        layout->opcode(opcode, opcodeName(opcode),
                       opcodeOffset, reader.position());
      return parameter;

    case 1:
      parameter.type = static_cast<char>(reader.readU8());
      break;

    case 2:
      parameter.defaultInteger = reader.readI32();
      break;

    case 4:
      parameter.autoDisable = false;
      break;

    case 5:
      parameter.defaultString = reader.readTerminatedString(10);
      break;

    default:
      throw std::runtime_error("Unknown parameter opcode");
    }
    if (layout)
        layout->opcode(opcode, opcodeName(opcode),
                       opcodeOffset, reader.position());
  }

  throw std::runtime_error("Parameter payload is missing terminator");
}

} // namespace eld::parameter
