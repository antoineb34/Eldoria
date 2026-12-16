#pragma once

#include <cstdint>
#include <optional>
#include <string>

namespace eld::floor {

struct FloorDefinition {
  std::optional<std::uint32_t> rgb;
  std::optional<std::uint16_t> textureId;
  std::optional<std::uint32_t> secondaryRgb;

  bool overlay = false;
  bool occlude = true;
  std::string name;

  bool operator==(const FloorDefinition &) const = default;
};

} // namespace eld::floor
