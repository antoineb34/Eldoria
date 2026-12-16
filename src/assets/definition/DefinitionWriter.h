#pragma once

#include <cstdint>
#include <span>
#include <vector>

namespace eld::definition {

struct DefinitionUpdate {
  std::uint16_t id;
  std::vector<std::uint8_t> data;
  std::vector<std::uint8_t> index;
};

class DefinitionWriter {
public:
  DefinitionUpdate append(std::span<const std::uint8_t> data,
                          std::span<const std::uint8_t> index,
                          std::span<const std::uint8_t> record) const;

  DefinitionUpdate replace(std::span<const std::uint8_t> data,
                           std::span<const std::uint8_t> index,
                           std::uint16_t id,
                           std::span<const std::uint8_t> record) const;
};

} // namespace eld::definition
