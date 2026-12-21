#include "definition/item/ItemDecoder.h"

#include <cstdint>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>

#include "binary/ByteReader.h"

namespace eld::item {

namespace {

std::optional<std::uint16_t> readOptionalId(eld::binary::ByteReader &reader) {
  const auto id = reader.readU16();

  return id == 65535 ? std::nullopt : std::optional{id};
}

std::optional<ItemWearPosition>
readWearPosition(eld::binary::ByteReader &reader) {
  const auto value = reader.readU8();

  if (value > static_cast<std::uint8_t>(ItemWearPosition::Quiver)) {
    return std::nullopt;
  }

  return static_cast<ItemWearPosition>(value);
}

} // namespace

ItemDefinition ItemDecoder::decode(std::span<const std::uint8_t> payload, eld::binary::BinaryLayout* layout) const {
  eld::binary::ByteReader reader(payload);
  if (layout)
    layout->clear();

  auto opcodeName = [](std::uint8_t opcode)
      -> std::string_view {
    switch (opcode) {
      case 0: return "Terminator";
      case 1: return "Inventory model";
      case 2: return "Name";
      case 3: return "Description";
      case 4: return "Inventory zoom";
      case 5: return "Rotation X";
      case 6: return "Rotation Y";
      case 7: return "Offset X";
      case 8: return "Offset Y";
      case 10: return "Native opcode 10";
      case 11: return "Stackable";
      case 12: return "Value";
      case 13: return "Wear position";
      case 14: return "Secondary wear position";
      case 16: return "Members only";
      case 23: return "Male model and offset";
      case 24: return "Secondary male model";
      case 25: return "Female model and offset";
      case 26: return "Secondary female model";
      case 27: return "Additional wear position";
      case 30: return "Ground action 1";
      case 31: return "Ground action 2";
      case 32: return "Ground action 3";
      case 33: return "Ground action 4";
      case 34: return "Ground action 5";
      case 35: return "Inventory action 1";
      case 36: return "Inventory action 2";
      case 37: return "Inventory action 3";
      case 38: return "Inventory action 4";
      case 39: return "Inventory action 5";
      case 40: return "Recolors";
      case 78: return "Additional male model";
      case 79: return "Additional female model";
      case 90: return "Male head model";
      case 91: return "Female head model";
      case 92: return "Secondary male head model";
      case 93: return "Secondary female head model";
      case 95: return "Rotation Z";
      case 97: return "Note item";
      case 98: return "Note template";
      case 100: return "Stack variant 1";
      case 101: return "Stack variant 2";
      case 102: return "Stack variant 3";
      case 103: return "Stack variant 4";
      case 104: return "Stack variant 5";
      case 105: return "Stack variant 6";
      case 106: return "Stack variant 7";
      case 107: return "Stack variant 8";
      case 108: return "Stack variant 9";
      case 109: return "Stack variant 10";
      case 110: return "Scale X";
      case 111: return "Scale Y";
      case 112: return "Scale Z";
      case 113: return "Ambient lighting";
      case 114: return "Contrast";
      case 115: return "Team";
      default: return "Native property";
    }
  };


  ItemDefinition item;

  // Opcodes

  while (!reader.atEnd()) {
    const auto opcodeOffset = reader.position();

    const auto opcode = reader.readU8();

    switch (opcode) {
    case 0:
      if (!reader.atEnd()) {
        throw std::runtime_error("Invalid item payload");
      }


      if (layout)
        layout->opcode(
            opcode, opcodeName(opcode),
            opcodeOffset, reader.position());

      return item;

    case 1:
      item.inventoryModelId = readOptionalId(reader);
      break;

    case 2:
      item.name = reader.readTerminatedString(10);
      break;

    case 3:
      item.description = reader.readTerminatedString(10);
      break;

    case 4:
      item.zoom = reader.readU16();
      break;

    case 5:
      item.rotationX = reader.readU16();
      break;

    case 6:
      item.rotationY = reader.readU16();
      break;

    case 7:
      item.offsetX = reader.readI16();
      break;

    case 8:
      item.offsetY = reader.readI16();
      break;

    case 10:
      item.opcode10Value = reader.readU16();
      break;

    case 11:
      item.stackable = true;
      break;

    case 12:
      item.value = reader.readU32();
      break;

    case 13:
      item.wearPosition = readWearPosition(reader);
      break;

    case 14:
      item.wearPosition2 = readWearPosition(reader);
      break;

    case 16:
      item.membersOnly = true;
      break;

    case 23:
      item.maleModelIds[0] = readOptionalId(reader);
      if (layout) layout->field("maleModelIds/0",opcodeOffset+1,reader.position());
      if (layout) layout->field("maleModelIds",opcodeOffset+1,reader.position());

      {
        const auto begin = reader.position();
        item.maleModelOffset = reader.readI8();
        if (layout) layout->field("maleModelOffset",begin,reader.position());
      }
      break;

    case 24:
      item.maleModelIds[1] = readOptionalId(reader);
      if (layout) layout->field("maleModelIds/1",opcodeOffset+1,reader.position());
      if (layout) layout->field("maleModelIds",opcodeOffset+1,reader.position());
      break;

    case 25:
      item.femaleModelIds[0] = readOptionalId(reader);
      if (layout) layout->field("femaleModelIds/0",opcodeOffset+1,reader.position());
      if (layout) layout->field("femaleModelIds",opcodeOffset+1,reader.position());

      {
        const auto begin = reader.position();
        item.femaleModelOffset = reader.readI8();
        if (layout) layout->field("femaleModelOffset",begin,reader.position());
      }
      break;

    case 26:
      item.femaleModelIds[1] = readOptionalId(reader);
      if (layout) layout->field("femaleModelIds/1",opcodeOffset+1,reader.position());
      if (layout) layout->field("femaleModelIds",opcodeOffset+1,reader.position());
      break;

    case 27:
      item.wearPosition3 = readWearPosition(reader);
      break;

    case 40: {
      const auto count = reader.readU8();

      item.recolors.reserve(count);

      for (std::uint8_t index = 0; index < count; ++index) {
        const auto begin = reader.position();
        const auto ordinal = item.recolors.size();
        item.recolors.push_back({reader.readU16(), reader.readU16()});
        if (layout) layout->field("recolors/"+std::to_string(ordinal),begin,reader.position());
      }

      break;
    }

    case 78:
      item.maleModelIds[2] = readOptionalId(reader);
      if (layout) layout->field("maleModelIds/2",opcodeOffset+1,reader.position());
      if (layout) layout->field("maleModelIds",opcodeOffset+1,reader.position());
      break;

    case 79:
      item.femaleModelIds[2] = readOptionalId(reader);
      if (layout) layout->field("femaleModelIds/2",opcodeOffset+1,reader.position());
      if (layout) layout->field("femaleModelIds",opcodeOffset+1,reader.position());
      break;

    case 90:
      item.maleHeadModelIds[0] = readOptionalId(reader);
      if (layout) layout->field("maleHeadModelIds/0",opcodeOffset+1,reader.position());
      break;

    case 91:
      item.femaleHeadModelIds[0] = readOptionalId(reader);
      if (layout) layout->field("femaleHeadModelIds/0",opcodeOffset+1,reader.position());
      break;

    case 92:
      item.maleHeadModelIds[1] = readOptionalId(reader);
      if (layout) layout->field("maleHeadModelIds/1",opcodeOffset+1,reader.position());
      break;

    case 93:
      item.femaleHeadModelIds[1] = readOptionalId(reader);
      if (layout) layout->field("femaleHeadModelIds/1",opcodeOffset+1,reader.position());
      break;

    case 95:
      item.rotationZ = reader.readU16();
      break;

    case 97:
      item.noteItemId = readOptionalId(reader);
      break;

    case 98:
      item.noteTemplateId = readOptionalId(reader);
      break;

    case 110:
      item.scaleX = reader.readU16();
      break;

    case 111:
      item.scaleY = reader.readU16();
      break;

    case 112:
      item.scaleZ = reader.readU16();
      break;

    case 113:
      item.ambient = reader.readI8();
      break;

    case 114:
      item.contrast = reader.readI8();
      break;

    case 115:
      item.team = reader.readU8();
      break;

    default:
      if (opcode >= 30 && opcode < 35) {
        std::string action = reader.readTerminatedString(10);

        if (action != "hidden") {
          item.groundActions[opcode - 30] = std::move(action);
        }

        break;
      }

      if (opcode >= 35 && opcode < 40) {
        item.inventoryActions[opcode - 35] = reader.readTerminatedString(10);

        break;
      }

      if (opcode >= 100 && opcode < 110) {
        ItemStackVariant &variant = item.stackVariants[opcode - 100];

        variant.itemId = readOptionalId(reader);

        variant.amount = reader.readU16();

        break;
      }

      throw std::runtime_error("Unknown item opcode " + std::to_string(opcode));

    }


    const auto decodedValue = [&]() -> std::string {
      const auto number = [](auto value) {
        return std::to_string(value);
      };

      const auto optionalId = [&](const auto& value) {
        return value ? number(*value) : std::string("None");
      };

      const auto flag = [](bool value) {
        return std::string(value ? "True" : "False");
      };

      const auto ids = [&](const auto& values) {
        std::string result;
        for (const auto& value : values) {
          if (!result.empty()) result += ", ";
          result += number(value);
        }
        return result.empty() ? std::string("None") : result;
      };

      const auto recolors = [&](const auto& values) {
        std::string result;
        for (const auto& value : values) {
          if (!result.empty()) result += ", ";
          result += number(value.source);
          result += " -> ";
          result += number(value.destination);
        }
        return result.empty() ? std::string("None") : result;
      };

      switch (opcode) {
      case 1: return optionalId(item.inventoryModelId);
      case 2: return item.name;
      case 3: return item.description;
      case 4: return number(item.zoom);
      case 5: return number(item.rotationX);
      case 6: return number(item.rotationY);
      case 7: return number(item.offsetX);
      case 8: return number(item.offsetY);
      case 11: return flag(item.stackable);
      case 12: return number(item.value);
      case 16: return flag(item.membersOnly);
      case 40: return recolors(item.recolors);
      case 95: return number(item.rotationZ);
      case 97: return optionalId(item.noteItemId);
      case 98: return optionalId(item.noteTemplateId);
      case 110: return number(item.scaleX);
      case 111: return number(item.scaleY);
      case 112: return number(item.scaleZ);
      case 113: return number(item.ambient);
      case 114: return number(item.contrast);
      case 115: return number(item.team);
      default: return {};
      }
    };

    if (layout)
      layout->opcode(
          opcode, opcodeName(opcode),
          opcodeOffset, reader.position(),
          decodedValue());
  }

  throw std::runtime_error("Item payload is missing terminator");
}

} // namespace eld::item
