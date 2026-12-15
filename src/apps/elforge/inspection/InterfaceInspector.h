#pragma once

#include <string>

#include "interface/WidgetStore.h"

namespace eld::elforge {

class InterfaceInspector {
public:
  static std::string inspect(const eld::interface::WidgetData &root,
                             const eld::interface::WidgetStore &repository);
};

} // namespace eld::elforge
