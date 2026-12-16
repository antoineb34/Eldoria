#include "definition/location/LocationEncoder.h"

#include <cstddef>
#include <limits>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>

#include "binary/ByteWriter.h"

namespace eld::location {

namespace {

using eld::binary::ByteWriter;

constexpr auto AbsentId = std::numeric_limits<std::uint16_t>::max();
constexpr auto MaxByte = std::numeric_limits<std::uint8_t>::max();
constexpr auto MaxRecordSize = std::numeric_limits<std::uint16_t>::max();

std::uint8_t checkedCount(std::size_t count, std::string_view field) {
  if (count > MaxByte) {
    throw std::invalid_argument("Location " + std::string(field) +
                                " exceeds the native byte count");
  }

  return static_cast<std::uint8_t>(count);
}

void writeText(ByteWriter &writer, std::uint8_t opcode, std::string_view value,
               std::string_view field) {
  if (value.find('\n') != std::string_view::npos) {
    throw std::invalid_argument("Location " + std::string(field) +
                                " contains the native string terminator");
  }
  if (value.size() > MaxRecordSize) {
    throw std::invalid_argument("Location " + std::string(field) +
                                " exceeds the native record size");
  }

  writer.writeU8(opcode);
  writer.writeBytes(std::span(
      reinterpret_cast<const std::uint8_t *>(value.data()), value.size()));
  writer.writeU8(10);
}

void writeFlag(ByteWriter &writer, std::uint8_t opcode, bool enabled) {
  if (enabled) {
    writer.writeU8(opcode);
  }
}

void writeByteField(ByteWriter &writer, std::uint8_t opcode, std::uint8_t value,
                    std::uint8_t defaultValue) {
  if (value != defaultValue) {
    writer.writeU8(opcode);
    writer.writeU8(value);
  }
}

void writeScale(ByteWriter &writer, std::uint8_t opcode, std::uint16_t scale) {
  if (scale != 128) {
    writer.writeU8(opcode);
    writer.writeU16(scale);
  }
}

void writeOffset(ByteWriter &writer, std::uint8_t opcode, std::int16_t offset) {
  if (offset != 0) {
    writer.writeU8(opcode);
    writer.writeI16(offset);
  }
}

void writeOptionalId(ByteWriter &writer, std::optional<std::uint16_t> id,
                     std::string_view field) {
  if (id == AbsentId) {
    throw std::invalid_argument("Location " + std::string(field) +
                                " uses the reserved ID 65535");
  }

  writer.writeU16(id.value_or(AbsentId));
}

void writeModels(ByteWriter &writer, const std::vector<LocationModel> &models) {
  if (models.empty()) {
    return;
  }

  const bool typed = models.front().type.has_value();
  writer.writeU8(typed ? 1 : 5);
  writer.writeU8(checkedCount(models.size(), "model list"));

  for (const auto &model : models) {
    if (model.type.has_value() != typed) {
      throw std::invalid_argument(
          "Location models must all use the same reference format");
    }

    writer.writeU16(model.id);
    if (typed) {
      writer.writeU8(*model.type);
    }
  }
}

void writeMorphs(ByteWriter &writer, const LocationDefinition &location) {
  if (location.morphIds.empty()) {
    if (location.morphVarbitId || location.morphVarpId ||
        location.morphFallbackId) {
      throw std::invalid_argument(
          "Location morph table requires an indexed entry");
    }
    return;
  }

  writer.writeU8(location.morphFallbackId ? 92 : 77);
  writeOptionalId(writer, location.morphVarbitId, "morph varbit ID");
  writeOptionalId(writer, location.morphVarpId, "morph varp ID");
  if (location.morphFallbackId) {
    writeOptionalId(writer, location.morphFallbackId, "morph fallback ID");
  }
  writer.writeU8(
      checkedCount(location.morphIds.size() - 1, "morph count minus one"));
  for (const auto id : location.morphIds) {
    writeOptionalId(writer, id, "indexed morph ID");
  }
}

} // namespace

std::vector<std::uint8_t>
LocationEncoder::encode(const LocationDefinition &location) const {
  ByteWriter writer;

  writeModels(writer, location.models);
  if (location.name != "null") {
    writeText(writer, 2, location.name, "name");
  }
  if (!location.description.empty()) {
    writeText(writer, 3, location.description, "description");
  }

  writeByteField(writer, 14, location.width, 1);
  writeByteField(writer, 15, location.length, 1);
  writeFlag(writer, 17, !location.solid);
  writeFlag(writer, 18, !location.impenetrable);
  if (location.interactionType) {
    writer.writeU8(19);
    writer.writeU8(*location.interactionType);
  }
  writeFlag(writer, 21, location.contouredGround);
  writeFlag(writer, 22, location.nonFlatShading);
  writeFlag(writer, 23, location.modelClipped);
  if (location.animationId) {
    writer.writeU8(24);
    writeOptionalId(writer, location.animationId, "animation ID");
  }
  writeByteField(writer, 28, location.decorDisplacement, 16);
  if (location.ambient != 0) {
    writer.writeU8(29);
    writer.writeI8(location.ambient);
  }
  for (std::size_t index = 0; index < location.actions.size(); ++index) {
    const auto &action = location.actions[index];
    if (action == "hidden") {
      throw std::invalid_argument("Location action slot " +
                                  std::to_string(index) +
                                  " uses the reserved value 'hidden'");
    }
    if (!action.empty()) {
      writeText(writer, static_cast<std::uint8_t>(30 + index), action,
                "action");
    }
  }
  if (location.contrast != 0) {
    writer.writeU8(39);
    writer.writeI8(location.contrast);
  }
  if (!location.recolors.empty()) {
    writer.writeU8(40);
    writer.writeU8(checkedCount(location.recolors.size(), "recolor list"));
    for (const auto &recolor : location.recolors) {
      writer.writeU16(recolor.source);
      writer.writeU16(recolor.destination);
    }
  }
  if (location.mapFunctionId) {
    writer.writeU8(60);
    writeOptionalId(writer, location.mapFunctionId, "map function ID");
  }
  writeFlag(writer, 62, location.rotated);
  writeFlag(writer, 64, !location.castsShadow);
  writeScale(writer, 65, location.scaleX);
  writeScale(writer, 66, location.scaleY);
  writeScale(writer, 67, location.scaleZ);
  if (location.mapSceneId) {
    writer.writeU8(68);
    writeOptionalId(writer, location.mapSceneId, "map scene ID");
  }
  writeByteField(writer, 69, location.surroundings, 0);
  writeOffset(writer, 70, location.offsetX);
  writeOffset(writer, 71, location.offsetY);
  writeOffset(writer, 72, location.offsetZ);
  writeFlag(writer, 73, location.obstructsGround);
  writeFlag(writer, 74, location.hollow);
  if (location.supportItems) {
    writer.writeU8(75);
    writer.writeU8(*location.supportItems);
  }
  writeMorphs(writer, location);

  writer.writeU8(0);
  if (writer.size() > MaxRecordSize) {
    throw std::invalid_argument("Location exceeds the native record size");
  }
  return writer.takeData();
}

} // namespace eld::location
