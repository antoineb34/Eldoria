#include "definition/identity_kit/IdentityKitDecoder.h"

#include <cstdint>
#include <span>
#include <stdexcept>

#include "binary/ByteReader.h"

namespace eld::identity_kit {

IdentityKitDefinition
IdentityKitDecoder::decode(std::span<const std::uint8_t> payload, eld::binary::BinaryLayout* layout) const {
  eld::binary::ByteReader reader(payload);
    if (layout) layout->clear();

    const auto opcodeName = [](std::uint8_t code) -> std::string_view {
        switch (code) {
            case 0: return "Terminator";
            case 1: return "Body part";
            case 2: return "Body models";
            case 3: return "Selectable flag";
            case 40: return "Recolor source 0";
            case 41: return "Recolor source 1";
            case 42: return "Recolor source 2";
            case 43: return "Recolor source 3";
            case 44: return "Recolor source 4";
            case 45: return "Recolor source 5";
            case 46: return "Recolor source 6";
            case 47: return "Recolor source 7";
            case 48: return "Recolor source 8";
            case 49: return "Recolor source 9";
            case 50: return "Recolor destination 0";
            case 51: return "Recolor destination 1";
            case 52: return "Recolor destination 2";
            case 53: return "Recolor destination 3";
            case 54: return "Recolor destination 4";
            case 55: return "Recolor destination 5";
            case 56: return "Recolor destination 6";
            case 57: return "Recolor destination 7";
            case 58: return "Recolor destination 8";
            case 59: return "Recolor destination 9";
            case 60: return "Head model 0";
            case 61: return "Head model 1";
            case 62: return "Head model 2";
            case 63: return "Head model 3";
            case 64: return "Head model 4";
            default: return "Native property";
        }
    };


  IdentityKitDefinition kit;

  // Properties

  while (!reader.atEnd()) {
    const auto opcodeOffset = reader.position();
    const auto opcode = reader.readU8();

    switch (opcode) {
    case 0:
      if (!reader.atEnd()) {
        throw std::runtime_error("Invalid identity-kit layout");
      }

      if (layout)
        layout->opcode(opcode, opcodeName(opcode),
                       opcodeOffset, reader.position());
      return kit;

    case 1:
      kit.bodyPartId = reader.readU8();
      break;

    case 2: {
      const auto count = reader.readU8();

      kit.modelIds.reserve(count);

      for (std::uint8_t index = 0; index < count; ++index) {
        const auto begin=reader.position();
        const auto ordinal=kit.modelIds.size();
        kit.modelIds.push_back(reader.readU16());
        if (layout) layout->field("modelIds/"+std::to_string(ordinal),begin,reader.position());
      }

      break;
    }

    case 3:
      kit.selectable = false;
      break;

    default:
      if (opcode >= 40 && opcode < 50) {
        kit.recolorSources[opcode - 40] = reader.readU16();

        break;
      }

      if (opcode >= 50 && opcode < 60) {
        kit.recolorDestinations[opcode - 50] = reader.readU16();

        break;
      }

      if (opcode >= 60 && opcode < 65) {
        kit.headModelIds[opcode - 60] = reader.readU16();
        if (layout) layout->field("headModelIds/"+std::to_string(opcode-60),opcodeOffset+1,reader.position());

        break;
      }

      throw std::runtime_error("Unknown identity-kit opcode");
    }
    if (layout)
        layout->opcode(opcode, opcodeName(opcode),
                       opcodeOffset, reader.position());
  }

  throw std::runtime_error("Identity-kit payload is missing terminator");
}

} // namespace eld::identity_kit
