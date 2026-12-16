#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

namespace eld::identity_kit {

struct IdentityKitDefinition {
  std::optional<std::uint8_t> bodyPartId;
  bool selectable = true;

  std::vector<std::uint16_t> modelIds;

  std::array<std::optional<std::uint16_t>, 10> recolorSources;
  std::array<std::optional<std::uint16_t>, 10> recolorDestinations;
  std::array<std::optional<std::uint16_t>, 5> headModelIds;
  bool operator==(const IdentityKitDefinition&) const = default;
};

} // namespace eld::identity_kit
