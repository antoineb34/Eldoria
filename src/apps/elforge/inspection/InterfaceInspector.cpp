#include "inspection/InterfaceInspector.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <sstream>
#include <string>

namespace eld::elforge {

namespace {

void appendInterfaceDump(std::ostringstream &stream,
                         const eld::interface::WidgetDefinition &widget,
                         const eld::interface::WidgetStore &repository,
                         int depth, int x, int y) {
  const std::string indent(static_cast<std::size_t>(depth) * 2, ' ');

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
           << " nonEmpty=0 padding=" << static_cast<int>(widget.inventoryPaddingX) << ","
           << static_cast<int>(widget.inventoryPaddingY) << "\n";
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

  for (const eld::interface::WidgetChild &child : widget.children) {
    const auto childWidget =
        repository.find(child.id);

    if (!childWidget) {
      stream << indent << "  missing-child id=" << child.id
             << " pos=" << child.x << "," << child.y << "\n";

      continue;
    }

    appendInterfaceDump(stream, *childWidget, repository, depth + 1,
                        x + child.x, y + child.y);
  }
}

} // namespace

std::string
InterfaceInspector::inspect(const eld::interface::WidgetDefinition &root,
                            const eld::interface::WidgetStore &repository) {
  std::ostringstream stream;

  stream << "Interface subtree dump\n";
  stream << "======================\n";

  appendInterfaceDump(stream, root, repository, 0, 0, 0);

  return stream.str();
}

} // namespace eld::elforge
