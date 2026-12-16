#pragma once

#include <string>

#include "widget/WidgetStore.h"

namespace eld::elforge {

class InterfaceInspector {
public:
  static std::string inspect(const eld::interface::WidgetDefinition &root,
                             const eld::interface::WidgetStore &repository);
};

} // namespace eld::elforge
