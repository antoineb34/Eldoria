#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>
#include <unordered_set>
#include <utility>

#include "views/interface/InterfaceViewState.h"

#include "widget/WidgetStore.h"
#include "inspection/WidgetDump.h"

namespace eld::elforge {

class InterfaceView {
public:
  std::optional<InterfaceViewState>
  build(const eld::interface::WidgetDefinition &root,
        const eld::interface::WidgetStore &repository) const {
    Traversal traversal;
    auto rootNode = buildNode(std::make_shared<const eld::interface::WidgetDefinition>(root),
                              repository, 0, 0, traversal);

    if (!rootNode.has_value()) {
      return std::nullopt;
    }

    InterfaceViewState state;

    state.rootId = root.id;
    state.truncated = traversal.truncated;

    const auto [width, height] = viewSize(root);

    state.width = width;

    state.height = height;

    state.root = std::move(*rootNode);

    return state;
  }

  static constexpr int SlotSize = 32;

  static std::pair<int,int> viewSize(const eld::interface::WidgetDefinition& widget) {
    if (widget.type != 2 && widget.type != 7)
      return {std::max<int>(1,widget.width),std::max<int>(1,widget.height)};
    // Type 7 uses signed 16-bit padding. Keep extreme layouts representable
    // when adding the canvas origin to their dimensions during clipping.
    const auto extent = [](int slots, std::int64_t padding) {
      const auto pixels = slots * SlotSize + padding * std::max(slots - 1, 0);
      return static_cast<int>(std::clamp<std::int64_t>(pixels,1,std::numeric_limits<int>::max()/2));
    };
    return {extent(widget.width,widget.type == 2 ? widget.inventoryPaddingX : widget.itemPaddingX),
            extent(widget.height,widget.type == 2 ? widget.inventoryPaddingY : widget.itemPaddingY)};
  }

  static std::pair<int,int> inventoryOffset(const eld::interface::WidgetDefinition& widget,
                                            const eld::interface::WidgetSpriteSlot& slot) {
    if (!widget.width) return {slot.x,slot.y};
    return {slot.x + (slot.slot % widget.width) * (SlotSize + widget.inventoryPaddingX),
            slot.y + (slot.slot / widget.width) * (SlotSize + widget.inventoryPaddingY)};
  }

private:
  // Shared subtrees can expand exponentially even without a cycle. Limit
  // child references per frame and retain each source record by reference.
  struct Traversal {
    std::unordered_set<std::uint16_t> stack;
    std::size_t remaining = 4096;
    bool truncated = false;
  };

  static constexpr float Pi = 3.14159265358979323846f;

  static float modelAngle(std::uint16_t value) {
    return static_cast<float>(value) * ((Pi * 2.0f) / 2048.0f);
  }

  static eld::math::Vec3 modelRotation(std::uint16_t pitchValue,
                                       std::uint16_t yawValue) {
    const float pitch = modelAngle(pitchValue);

    const float yaw = modelAngle(yawValue);

    // RS317 applies yaw first, then pitch.
    //
    // Graphics has already converted source Y -> -Y. The exact
    // target linear transform is therefore:
    //
    //     Ry(yaw) * Rx(-pitch)
    //
    // Eldoria's generic Transform emits Rx * Ry * Rz, so convert
    // the source rotation matrix into that Euler order here.
    const float sinPitch = std::sin(pitch);
    const float cosPitch = std::cos(pitch);
    const float sinYaw = std::sin(yaw);
    const float cosYaw = std::cos(yaw);

    const float y = std::asin(std::clamp(sinYaw * cosPitch, -1.0f, 1.0f));

    const float x = std::atan2(-sinPitch, cosPitch * cosYaw);

    const float z = std::atan2(-sinPitch * sinYaw, cosYaw);

    return {x, y, z};
  }

  static std::optional<InterfaceViewModel>
  buildModel(const eld::interface::WidgetDefinition &widget) {
    if (widget.type != 6 || !widget.modelId.has_value()) {
      return std::nullopt;
    }

    InterfaceViewModel model;

    model.modelId = *widget.modelId;

    model.rotation =
        modelRotation(widget.modelRotationX, widget.modelRotationY);

    model.depth = static_cast<float>(widget.modelZoom);

    return model;
  }

  std::optional<InterfaceViewNode>
  buildNode(std::shared_ptr<const eld::interface::WidgetDefinition> source,
            const eld::interface::WidgetStore &repository, int x, int y,
            Traversal& traversal) const {
    const auto& widget = *source;
    auto& stack = traversal.stack;
    if (stack.size() >= forge::WidgetHierarchyDepth) {
      traversal.truncated = true;
      return std::nullopt;
    }
    if (stack.contains(widget.id)) {
      return std::nullopt;
    }

    stack.insert(widget.id);

    InterfaceViewNode node;

    node.widget = std::move(source);

    node.x = x;
    node.y = y;

    node.model = buildModel(widget);

    for (const eld::interface::WidgetChild &child : widget.children) {
      if (!traversal.remaining) {
        traversal.truncated = true;
        break;
      }
      --traversal.remaining;
      const auto childWidget =
          repository.find(child.id);

      if (!childWidget) {
        continue;
      }

      std::optional<InterfaceViewNode> childNode =
          buildNode(childWidget, repository, child.x, child.y, traversal);

      if (childNode.has_value()) {
        node.children.push_back(std::move(*childNode));
      }
    }

    stack.erase(widget.id);

    return node;
  }
};

} // namespace eld::elforge
