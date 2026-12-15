#include "content/definition/DefinitionWriter.h"

#include <cstddef>
#include <limits>
#include <stdexcept>

#include "binary/ByteWriter.h"
#include "content/definition/DefinitionIndex.h"

namespace eld::definition {

namespace {

using eld::binary::ByteWriter;

constexpr auto WordSize = sizeof(std::uint16_t);
constexpr auto MaxWord = std::numeric_limits<std::uint16_t>::max();

std::uint16_t recordSize(std::span<const std::uint8_t> record) {
  if (record.empty() || record.size() > MaxWord) {
    throw std::invalid_argument(
        "Definition record length is outside 1 through 65535");
  }
  return static_cast<std::uint16_t>(record.size());
}

} // namespace

DefinitionUpdate
DefinitionWriter::append(std::span<const std::uint8_t> data,
                         std::span<const std::uint8_t> index,
                         std::span<const std::uint8_t> record) const {
  const DefinitionIndex definitions(data, index, "Definition table");
  const auto size = recordSize(record);
  if (definitions.count() == MaxWord) {
    throw std::out_of_range("Definition table has no free ID");
  }
  const auto id = static_cast<std::uint16_t>(definitions.count());
  const auto newCount = static_cast<std::uint16_t>(id + 1);

  ByteWriter updatedData(data.size() + size);
  updatedData.writeU16(newCount);
  updatedData.writeBytes(data.subspan(WordSize));
  updatedData.writeBytes(record);

  ByteWriter updatedIndex(index.size() + WordSize);
  updatedIndex.writeU16(newCount);
  updatedIndex.writeBytes(index.subspan(WordSize));
  updatedIndex.writeU16(size);

  return {id, updatedData.takeData(), updatedIndex.takeData()};
}

DefinitionUpdate
DefinitionWriter::replace(std::span<const std::uint8_t> data,
                          std::span<const std::uint8_t> index, std::uint16_t id,
                          std::span<const std::uint8_t> record) const {
  const DefinitionIndex definitions(data, index, "Definition table");
  const auto previous = definitions.record(id, data);
  const auto size = recordSize(record);
  const auto offset = static_cast<std::size_t>(previous.data() - data.data());

  ByteWriter updatedData(data.size() - previous.size() + size);
  updatedData.writeBytes(data.first(offset));
  updatedData.writeBytes(record);
  updatedData.writeBytes(data.subspan(offset + previous.size()));

  ByteWriter updatedIndex(index.size());
  updatedIndex.writeBytes(index);
  updatedIndex.setU16(WordSize + static_cast<std::size_t>(id) * WordSize, size);

  return {id, updatedData.takeData(), updatedIndex.takeData()};
}

} // namespace eld::definition
