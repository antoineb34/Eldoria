#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>
#include "binary/ByteRange.h"

namespace eld::definition {

class DefinitionIndex {
public:
  DefinitionIndex(std::span<const std::uint8_t> data,
                  std::span<const std::uint8_t> index, std::string_view name);

  std::size_t count() const;

  eld::binary::ByteRange recordRange(std::uint16_t id) const;
  eld::binary::ByteRange indexRange(std::uint16_t id) const;

  // The caller supplies the corresponding data payload, which owns the bytes.
  std::span<const std::uint8_t>
  record(std::uint16_t id, std::span<const std::uint8_t> data) const;

private:
  std::vector<std::size_t> offsets_;
};

} // namespace eld::definition
