#pragma once

#include <cstdint>
#include <unordered_set>

#include "definition/widget/WidgetDefinition.h"
#include "interface/WidgetResource.h"

namespace eld::interface {

class WidgetStore;

class WidgetAssembler {
public:
  explicit WidgetAssembler(const WidgetStore &widgets);

  WidgetResource assemble(std::uint16_t rootId) const;

private:
  WidgetNode assembleNode(const WidgetDefinition &data, std::int16_t x,
                          std::int16_t y,
                          std::unordered_set<std::uint16_t> &stack) const;

  const WidgetStore &widgets_;
};

} // namespace eld::interface
