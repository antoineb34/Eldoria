#include "definition/location/LocationDecoder.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>

#include "binary/ByteReader.h"

namespace eld::location {

namespace {

std::optional<std::uint16_t> readOptionalId(eld::binary::ByteReader &reader) {
  const auto id = reader.readU16();

  return id == 65535 ? std::nullopt : std::optional{id};
}

void readMorphs(eld::binary::ByteReader &reader, LocationDefinition &location,
                bool hasFallback, eld::binary::BinaryLayout* layout) {
  auto begin = reader.position();
  location.morphVarbitId = readOptionalId(reader);
  if (layout) layout->field("morphVarbitId",begin,reader.position());

  begin = reader.position();
  location.morphVarpId = readOptionalId(reader);
  if (layout) layout->field("morphVarpId",begin,reader.position());

  begin = reader.position();
  location.morphFallbackId = hasFallback ? readOptionalId(reader) : std::nullopt;
  if (layout && hasFallback) layout->field("morphFallbackId",begin,reader.position());

  begin = reader.position();
  const auto count = reader.readU8();

  location.morphIds.clear();
  location.morphIds.reserve(static_cast<std::size_t>(count) + 1);

  for (std::uint16_t index = 0; index <= count; ++index) {
    location.morphIds.push_back(readOptionalId(reader));
  }
  if (layout) layout->field("morphIds",begin,reader.position());
}

} // namespace

LocationDefinition
LocationDecoder::decode(std::span<const std::uint8_t> payload, eld::binary::BinaryLayout* layout) const {
  eld::binary::ByteReader reader(payload);
  if (layout)
    layout->clear();

  auto opcodeName = [](std::uint8_t opcode)
      -> std::string_view {
    switch (opcode) {
      case 0: return "Terminator";
      case 1: return "Typed models";
      case 2: return "Name";
      case 3: return "Description";
      case 5: return "Models";
      case 14: return "Width";
      case 15: return "Length";
      case 17: return "Solidity";
      case 18: return "Projectile collision";
      case 19: return "Interaction type";
      case 21: return "Ground contour";
      case 22: return "Shading";
      case 23: return "Model clipping";
      case 24: return "Animation";
      case 28: return "Decoration displacement";
      case 29: return "Ambient lighting";
      case 30: return "Interaction 1";
      case 31: return "Interaction 2";
      case 32: return "Interaction 3";
      case 33: return "Interaction 4";
      case 34: return "Interaction 5";
      case 39: return "Contrast";
      case 40: return "Recolors";
      case 60: return "Map function";
      case 62: return "Rotation flag";
      case 64: return "Shadow flag";
      case 65: return "Scale X";
      case 66: return "Scale Y";
      case 67: return "Scale Z";
      case 68: return "Map scene";
      case 69: return "Surroundings";
      case 70: return "Offset X";
      case 71: return "Offset Y";
      case 72: return "Offset Z";
      case 73: return "Ground obstruction";
      case 74: return "Hollow flag";
      case 75: return "Item support";
      case 77: return "Morph definitions";
      case 92: return "Morphs with fallback";
      default: return "Native property";
    }
  };


  LocationDefinition location;

  // Opcodes

  while (!reader.atEnd()) {
    const auto opcodeOffset = reader.position();

    const auto opcode = reader.readU8();

    switch (opcode) {
    case 0:
      if (!reader.atEnd()) {
        throw std::runtime_error("Invalid location payload");
      }


      if (layout)
        layout->opcode(
            opcode, opcodeName(opcode),
            opcodeOffset, reader.position());

      return location;

    case 1: {
      const auto count = reader.readU8();

      location.models.clear();
      location.models.reserve(count);

      for (std::uint8_t index = 0; index < count; ++index) {
        const auto begin=reader.position();
        const auto id=reader.readU16();
        const auto typeOffset=reader.position();
        const auto type=reader.readU8();
        location.models.push_back({id,type});
        if (layout) {
          const auto field="models/"+std::to_string(index);
          layout->field(field+"/id",begin,typeOffset);
          layout->field(field+"/type",typeOffset,reader.position());
        }
      }

      break;
    }

    case 2:
      location.name = reader.readTerminatedString(10);
      break;

    case 3:
      location.description = reader.readTerminatedString(10);
      break;

    case 5: {
      const auto count = reader.readU8();

      location.models.clear();
      location.models.reserve(count);

      for (std::uint8_t index = 0; index < count; ++index) {
        const auto begin=reader.position();
        location.models.push_back({reader.readU16(), std::nullopt});
        if (layout) layout->field("models/"+std::to_string(index)+"/id",begin,reader.position());
      }

      break;
    }

    case 14:
      location.width = reader.readU8();
      break;

    case 15:
      location.length = reader.readU8();
      break;

    case 17:
      location.solid = false;
      break;

    case 18:
      location.impenetrable = false;
      break;

    case 19:
      location.interactionType = reader.readU8();
      break;

    case 21:
      location.contouredGround = true;
      break;

    case 22:
      location.nonFlatShading = true;
      break;

    case 23:
      location.modelClipped = true;
      break;

    case 24:
      location.animationId = readOptionalId(reader);
      break;

    case 28:
      location.decorDisplacement = reader.readU8();
      break;

    case 29:
      location.ambient = reader.readI8();
      break;

    case 39:
      location.contrast = reader.readI8();
      break;

    case 40: {
      const auto count = reader.readU8();

      location.recolors.reserve(count);

      for (std::uint8_t index = 0; index < count; ++index) {
        const auto begin = reader.position();
        const auto ordinal = location.recolors.size();
        location.recolors.push_back({reader.readU16(), reader.readU16()});
        if (layout) layout->field("recolors/"+std::to_string(ordinal),begin,reader.position());
      }

      break;
    }

    case 60:
      location.mapFunctionId = readOptionalId(reader);
      break;

    case 62:
      location.rotated = true;
      break;

    case 64:
      location.castsShadow = false;
      break;

    case 65:
      location.scaleX = reader.readU16();
      break;

    case 66:
      location.scaleY = reader.readU16();
      break;

    case 67:
      location.scaleZ = reader.readU16();
      break;

    case 68:
      location.mapSceneId = readOptionalId(reader);
      break;

    case 69:
      location.surroundings = reader.readU8();
      break;

    case 70:
      location.offsetX = reader.readI16();
      break;

    case 71:
      location.offsetY = reader.readI16();
      break;

    case 72:
      location.offsetZ = reader.readI16();
      break;

    case 73:
      location.obstructsGround = true;
      break;

    case 74:
      location.hollow = true;
      break;

    case 75:
      location.supportItems = reader.readU8();
      break;

    case 77:
      readMorphs(reader, location, false, layout);
      break;

    case 92:
      readMorphs(reader, location, true, layout);
      break;

    default:
      if (opcode >= 30 && opcode < 35) {
        std::string action = reader.readTerminatedString(10);

        if (action != "hidden") {
          location.actions[opcode - 30] = std::move(action);
        }

        break;
      }

      throw std::runtime_error("Unknown location opcode " +
                               std::to_string(opcode));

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
      case 2: return location.name;
      case 3: return location.description;
      case 14: return number(location.width);
      case 15: return number(location.length);
      case 17: return flag(location.solid);
      case 18: return flag(location.impenetrable);
      case 21: return flag(location.contouredGround);
      case 22: return flag(location.nonFlatShading);
      case 23: return flag(location.modelClipped);
      case 24: return optionalId(location.animationId);
      case 28: return number(location.decorDisplacement);
      case 29: return number(location.ambient);
      case 39: return number(location.contrast);
      case 40: return recolors(location.recolors);
      case 62: return flag(location.rotated);
      case 64: return flag(location.castsShadow);
      case 65: return number(location.scaleX);
      case 66: return number(location.scaleY);
      case 67: return number(location.scaleZ);
      case 70: return number(location.offsetX);
      case 71: return number(location.offsetY);
      case 72: return number(location.offsetZ);
      case 73: return flag(location.obstructsGround);
      case 74: return flag(location.hollow);
      default: return {};
      }
    };

    if (layout)
      layout->opcode(
          opcode, opcodeName(opcode),
          opcodeOffset, reader.position(),
          decodedValue());
  }

  throw std::runtime_error("Location payload is missing terminator");
}

} // namespace eld::location
