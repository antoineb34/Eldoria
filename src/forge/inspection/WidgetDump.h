#pragma once

#include <cstddef>
#include <string>

namespace eld::interface {
struct WidgetDefinition;
class WidgetStore;
}

namespace eld::forge {

inline constexpr std::size_t WidgetDumpBytes = 64 * 1024;
inline constexpr int WidgetHierarchyDepth = 64;

// Preserve the native bytes when enforcing the dump limit. UI and JSON
// clients convert the result to UTF-8 at the presentation boundary.
std::string widgetDump(const interface::WidgetDefinition& root,
                       const interface::WidgetStore& repository);

} // namespace eld::forge
