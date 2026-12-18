#include "definition/DefinitionIndex.h"

#include <stdexcept>
#include <string>

#include "binary/ByteReader.h"

namespace eld::definition {

DefinitionIndex::DefinitionIndex(std::span<const std::uint8_t> data,
                                 std::span<const std::uint8_t> index,
                                 std::string_view name) {
  eld::binary::ByteReader dataReader(data);
  eld::binary::ByteReader indexReader(index);

  constexpr auto wordSize = sizeof(std::uint16_t);
  if (!dataReader.canRead(wordSize) || !indexReader.canRead(wordSize)) {
    throw std::runtime_error(std::string(name) +
                             " data or index is missing its count");
  }
  const auto dataCount = dataReader.readU16();
  const auto indexCount = indexReader.readU16();
  if (dataCount != indexCount) {
    throw std::runtime_error(std::string(name) + " data/index count mismatch");
  }
  if (indexReader.remaining() !=
      static_cast<std::size_t>(indexCount) * wordSize) {
    throw std::runtime_error(std::string(name) +
                             " index length does not match its count");
  }

  offsets_.reserve(static_cast<std::size_t>(indexCount) + 1);
  offsets_.push_back(dataReader.position());
  for (std::uint16_t id = 0; id < indexCount; ++id) {
    const auto size = indexReader.readU16();
    if (size == 0 || !dataReader.canRead(size)) {
      throw std::runtime_error(std::string(name) + " record " +
                               std::to_string(id) +
                               " has an invalid data length");
    }
    dataReader.skip(size);
    offsets_.push_back(dataReader.position());
  }
  if (!dataReader.atEnd()) {
    throw std::runtime_error(std::string(name) +
                             " data contains unindexed bytes");
  }
}

std::size_t DefinitionIndex::count() const {
  return offsets_.size() - 1;
}

eld::binary::ByteRange
DefinitionIndex::recordRange(std::uint16_t id) const {
  if (id >= count())
    throw std::out_of_range("Definition ID outside index");

  return {
      offsets_[id],
      offsets_[id+1]-offsets_[id]
  };
}

eld::binary::ByteRange
DefinitionIndex::indexRange(std::uint16_t id) const {
  if (id >= count())
    throw std::out_of_range("Definition ID outside index");

  return {
      sizeof(std::uint16_t) *
          (static_cast<std::size_t>(id)+1),
      sizeof(std::uint16_t)
  };
}

std::span<const std::uint8_t>
DefinitionIndex::record(std::uint16_t id,
                        std::span<const std::uint8_t> data) const {
  if (id >= count()) {
    throw std::out_of_range("Definition ID " + std::to_string(id) +
                            " is outside the index");
  }
  if (data.size() != offsets_.back()) {
    throw std::invalid_argument(
        "Definition data length does not match the index");
  }

  const auto range = recordRange(id);
  return data.subspan(range.offset,range.size);
}

} // namespace eld::definition
