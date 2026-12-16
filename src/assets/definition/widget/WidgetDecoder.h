#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "definition/widget/WidgetDefinition.h"

namespace eld::interface {

struct WidgetRecord {
  WidgetDefinition definition;
  std::size_t bodyOffset;
  std::size_t bodySize;
};

struct WidgetTable {
  std::uint16_t capacity;
  std::vector<WidgetRecord> records;
};

class WidgetDecoder {
public:
  WidgetTable decode(std::span<const std::uint8_t> payload) const;
};

} // namespace eld::interface
