#include "inspection/WidgetDump.h"

#include <array>
#include <cstdint>
#include <ostream>
#include <streambuf>
#include <string_view>
#include <unordered_set>

#include "widget/WidgetStore.h"

namespace eld::forge {
namespace {

// Stop both output and traversal at the limit. A single string, or a graph
// reusing the same subtree at many different offsets, can be very large.
class DumpBuffer final : public std::streambuf {
public:
  DumpBuffer() { setp(bytes_.data(), bytes_.data() + bytes_.size()); }

  std::string text() const {
    std::string result(pbase(), pptr());
    if (truncated_) {
      constexpr std::string_view marker = "\n[truncated at byte limit]\n";
      result.resize(WidgetDumpBytes - marker.size());
      result.append(marker);
    }
    return result;
  }

private:
  int_type overflow(int_type) override {
    truncated_ = true;
    return traits_type::eof();
  }

  std::array<char,WidgetDumpBytes> bytes_;
  bool truncated_ = false;
};

void appendInterfaceDump(std::ostream &stream,
                         const eld::interface::WidgetDefinition &widget,
                         const eld::interface::WidgetStore &repository,
                         std::unordered_set<std::uint16_t>& ancestors,
                         int depth, int x, int y) {
  const std::string indent(static_cast<std::size_t>(depth) * 2, ' ');

  if (!ancestors.insert(widget.id).second) {
    stream << indent << "[cycle id=" << widget.id << "]\n";
    return;
  }

  stream << indent << "id=" << widget.id
         << " type=" << static_cast<int>(widget.type)
         << " action=" << static_cast<int>(widget.actionType)
         << " content=" << widget.contentType << " pos=" << x << "," << y
         << " size=" << widget.width << "x" << widget.height
         << " scroll=" << widget.scrollHeight
         << " hidden=" << (widget.hidden ? "yes" : "no")
         << " children=" << widget.children.size() << "\n";

  if (!widget.text.empty()) {
    stream << indent << "  text=\"" << widget.text << "\"\n";
  }

  if (!widget.secondaryText.empty()) {
    stream << indent << "  secondaryText=\"" << widget.secondaryText << "\"\n";
  }

  if (!widget.sprite.empty()) {
    stream << indent << "  sprite=\"" << widget.sprite << "\"\n";
  }

  if (!widget.secondarySprite.empty()) {
    stream << indent << "  secondarySprite=\"" << widget.secondarySprite
           << "\"\n";
  }

  if (widget.modelId.has_value()) {
    stream << indent << "  model=" << *widget.modelId
           << " zoom=" << widget.modelZoom << " rot=" << widget.modelRotationX
           << "," << widget.modelRotationY << "\n";
  }

  if (widget.secondaryModelId.has_value()) {
    stream << indent << "  secondaryModel=" << *widget.secondaryModelId << "\n";
  }

  if (widget.animationId.has_value()) {
    stream << indent << "  animation=" << *widget.animationId << "\n";
  }

  if (widget.secondaryAnimationId.has_value()) {
    stream << indent << "  secondaryAnimation=" << *widget.secondaryAnimationId
           << "\n";
  }

  if ((widget.type == 2 || widget.type == 7) && widget.width && widget.height) {
    stream << indent << "  items=" << static_cast<std::size_t>(widget.width) * widget.height
           << " padding=" << (widget.type == 2 ? widget.inventoryPaddingX : widget.itemPaddingX)
           << "," << (widget.type == 2 ? widget.inventoryPaddingY : widget.itemPaddingY) << "\n";
  }

  if (!widget.inventorySprites.empty()) {
    stream << indent << "  inventorySprites=" << widget.inventorySprites.size()
           << "\n";

    for (const eld::interface::WidgetSpriteSlot &slot :
         widget.inventorySprites) {
      stream << indent << "    slot=" << static_cast<int>(slot.slot)
             << " pos=" << slot.x << "," << slot.y << " sprite=\""
             << slot.sprite << "\"\n";
    }
  }

  if (depth + 1 >= WidgetHierarchyDepth && !widget.children.empty()) {
    stream << indent << "  [truncated at depth limit]\n";
  } else {
    for (const auto& child : widget.children) {
      if (!stream) break;
      const auto childWidget = repository.find(child.id);
      if (!childWidget) {
        stream << indent << "  missing-child id=" << child.id
               << " pos=" << child.x << "," << child.y << "\n";
        continue;
      }
      appendInterfaceDump(stream, *childWidget, repository, ancestors,
                          depth + 1, x + child.x, y + child.y);
    }
  }
  ancestors.erase(widget.id);
}

} // namespace

std::string widgetDump(const interface::WidgetDefinition& root,
                       const interface::WidgetStore& repository) {
  DumpBuffer buffer;
  std::ostream stream(&buffer);
  std::unordered_set<std::uint16_t> ancestors;
  stream << "Interface subtree dump\n======================\n";
  appendInterfaceDump(stream, root, repository, ancestors, 0, 0, 0);
  return buffer.text();
}

} // namespace eld::forge
