#include "definition/npc/NpcDecoder.h"

#include <cstdint>
#include <span>
#include <stdexcept>
#include <utility>

#include "binary/ByteReader.h"

namespace eld::npc {

namespace {

std::optional<std::uint16_t> readOptionalId(eld::binary::ByteReader &reader) {
  const std::uint16_t id = reader.readU16();

  return id == 65535 ? std::nullopt : std::optional{id};
}

void readMorphs(eld::binary::ByteReader &reader, NpcDefinition &npc,
                bool hasFallback, eld::binary::BinaryLayout* layout) {
  auto begin = reader.position();
  npc.morphVarbitId = readOptionalId(reader);
  if (layout) layout->field("morphVarbitId",begin,reader.position());

  begin = reader.position();
  npc.morphVarpId = readOptionalId(reader);
  if (layout) layout->field("morphVarpId",begin,reader.position());

  std::optional<std::uint16_t> fallback;

  if (hasFallback) {
    begin = reader.position();
    fallback = readOptionalId(reader);
    if (layout) layout->field("morphIds",begin,reader.position());
  }

  begin = reader.position();
  const std::uint8_t count = reader.readU8();

  npc.morphIds.reserve(static_cast<std::size_t>(count) + 2);

  for (std::uint16_t index = 0; index <= count; ++index) {
    npc.morphIds.push_back(readOptionalId(reader));
  }
  if (layout) layout->field("morphIds",begin,reader.position());

  if (hasFallback) {
    npc.morphIds.push_back(fallback);
    npc.hasMorphFallback = true;
  }
}

} // namespace

NpcDefinition NpcDecoder::decode(std::span<const std::uint8_t> payload, eld::binary::BinaryLayout* layout) const {
  eld::binary::ByteReader reader(payload);
  if (layout)
    layout->clear();

  auto opcodeName = [](std::uint8_t opcode)
      -> std::string_view {
    switch (opcode) {
      case 0: return "Terminator";
      case 1: return "Body models";
      case 2: return "Name";
      case 3: return "Description";
      case 12: return "Size";
      case 13: return "Idle animation";
      case 14: return "Walk animation";
      case 17: return "Movement animations";
      case 30: return "Interaction 1";
      case 31: return "Interaction 2";
      case 32: return "Interaction 3";
      case 33: return "Interaction 4";
      case 34: return "Interaction 5";
      case 40: return "Recolors";
      case 60: return "Head models";
      case 90: return "Additional model";
      case 91: return "Additional model";
      case 92: return "Additional model";
      case 93: return "Minimap visibility";
      case 95: return "Combat level";
      case 97: return "Horizontal scale";
      case 98: return "Vertical scale";
      case 99: return "Render priority";
      case 100: return "Ambient lighting";
      case 101: return "Contrast";
      case 102: return "Head icon";
      case 103: return "Rotation speed";
      case 106: return "Morph definitions";
      case 107: return "Clickability";
      case 118: return "Morphs with fallback";
      default: return "Native property";
    }
  };


  NpcDefinition npc;

  while (!reader.atEnd()) {
    const auto opcodeOffset = reader.position();

    const std::uint8_t opcode = reader.readU8();

    switch (opcode) {
    case 0:
      if (!reader.atEnd()) {
        throw std::runtime_error("NPC payload contains trailing data");
      }


      if (layout)
        layout->opcode(
            opcode, opcodeName(opcode),
            opcodeOffset, reader.position());

      return npc;

    case 1: {
      const std::uint8_t count = reader.readU8();

      npc.modelIds.reserve(count);

      for (std::uint8_t index = 0; index < count; ++index) {
        const auto begin=reader.position();
        const auto ordinal=npc.modelIds.size();
        npc.modelIds.push_back(reader.readU16());
        if (layout) layout->field("modelIds/"+std::to_string(ordinal),begin,reader.position());
      }

      break;
    }

    case 2:
      npc.name = reader.readTerminatedString(10);
      break;

    case 3:
      npc.description = reader.readTerminatedString(10);
      break;

    case 12:
      npc.size = reader.readI8();
      break;

    case 13:
      npc.idleAnimationId = readOptionalId(reader);
      break;

    case 14:
    case 17: {
      const auto readAnimation = [&](std::string_view name) {
        const auto begin = reader.position();
        const auto id = readOptionalId(reader);
        if (layout) layout->field(name,begin,reader.position());
        return id;
      };
      npc.walkAnimationId = readAnimation("walkAnimationId");
      if (opcode == 17) {
        npc.turnAroundAnimationId = readAnimation("turnAroundAnimationId");
        npc.turnRightAnimationId = readAnimation("turnRightAnimationId");
        npc.turnLeftAnimationId = readAnimation("turnLeftAnimationId");
      }
      break;
    }

    case 40: {
      const std::uint8_t count = reader.readU8();

      npc.recolors.reserve(count);

      for (std::uint8_t index = 0; index < count; ++index) {
        const auto begin = reader.position();
        const auto ordinal = npc.recolors.size();
        npc.recolors.push_back({reader.readU16(), reader.readU16()});
        if (layout) layout->field("recolors/"+std::to_string(ordinal),begin,reader.position());
      }

      break;
    }

    case 60: {
      const std::uint8_t count = reader.readU8();

      npc.headModelIds.reserve(count);

      for (std::uint8_t index = 0; index < count; ++index) {
        const auto begin=reader.position();
        const auto ordinal=npc.headModelIds.size();
        npc.headModelIds.push_back(reader.readU16());
        if (layout) layout->field("headModelIds/"+std::to_string(ordinal),begin,reader.position());
      }

      break;
    }

    case 90:
    case 91:
    case 92:
      npc.additionalModelIds[opcode - 90] = readOptionalId(reader);
      if (layout) layout->field("additionalModelIds/"+std::to_string(opcode-90),opcodeOffset+1,reader.position());
      break;

    case 93:
      npc.visibleOnMinimap = false;
      break;

    case 95:
      npc.combatLevel = reader.readU16();
      break;

    case 97:
      npc.scaleX = reader.readU16();
      break;

    case 98:
      npc.scaleY = reader.readU16();
      break;

    case 99:
      npc.renderPriority = true;
      break;

    case 100:
      npc.ambient = reader.readI8();
      break;

    case 101:
      npc.contrast = reader.readI8();
      break;

    case 102:
      npc.headIconId = readOptionalId(reader);
      break;

    case 103:
      npc.rotationSpeed = reader.readU16();
      break;

    case 106:
      readMorphs(reader, npc, false, layout);
      break;

    case 107:
      npc.clickable = false;
      break;

    case 118:
      if (layout) layout->field("hasMorphFallback",opcodeOffset,reader.position());
      readMorphs(reader, npc, true, layout);
      break;

    default:
      if (opcode >= 30 && opcode < 35) {
        std::string action = reader.readTerminatedString(10);

        if (action != "hidden") {
          npc.actions[opcode - 30] = std::move(action);
        }

        break;
      }

      throw std::runtime_error("Unknown NPC opcode");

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
      case 1: return ids(npc.modelIds);
      case 2: return npc.name;
      case 3: return npc.description;
      case 12: return number(npc.size);
      case 13: return optionalId(npc.idleAnimationId);
      case 40: return recolors(npc.recolors);
      case 60: return ids(npc.headModelIds);
      case 93: return flag(npc.visibleOnMinimap);
      case 95: return optionalId(npc.combatLevel);
      case 97: return number(npc.scaleX);
      case 98: return number(npc.scaleY);
      case 99: return flag(npc.renderPriority);
      case 100: return number(npc.ambient);
      case 101: return number(npc.contrast);
      case 102: return optionalId(npc.headIconId);
      case 103: return number(npc.rotationSpeed);
      case 107: return flag(npc.clickable);
      default: return {};
      }
    };

    if (layout)
      layout->opcode(
          opcode, opcodeName(opcode),
          opcodeOffset, reader.position(),
          decodedValue());
  }

  throw std::runtime_error("NPC payload is missing terminator");
}

} // namespace eld::npc
