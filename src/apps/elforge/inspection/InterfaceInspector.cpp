#include "inspection/InterfaceInspector.h"

#include "inspection/WidgetDump.h"
#include "definition/NativeText.h"

namespace eld::elforge {

std::string InterfaceInspector::inspect(const eld::interface::WidgetDefinition& root,
                                        const eld::interface::WidgetStore& repository) {
  return forge::nativeTextUtf8(forge::widgetDump(root,repository));
}

} // namespace eld::elforge
