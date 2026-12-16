#include "definition/widget/WidgetEncoder.h"

#include <array>
#include <stdexcept>

#include "binary/ByteWriter.h"
#include "definition/widget/WidgetDecoder.h"

namespace eld::interface {

std::vector<std::uint8_t> WidgetEncoder::encode(const WidgetDefinition& widget) const {
    binary::ByteWriter writer;
    const auto byteCount = [&](std::size_t count) {
        if (count > 255) throw std::invalid_argument("Widget list exceeds 255 entries");
        writer.writeU8(static_cast<std::uint8_t>(count));
    };
    const auto wordCount = [&](std::size_t count) {
        if (count > 65535) throw std::invalid_argument("Widget list exceeds 65535 entries");
        writer.writeU16(static_cast<std::uint16_t>(count));
    };
    const auto reference = [&](std::optional<std::uint16_t> id) {
        if (id > 65279) throw std::invalid_argument("Widget reference exceeds the native range");
        if (id) {
            writer.writeU8(static_cast<std::uint8_t>((*id >> 8) + 1));
            writer.writeU8(static_cast<std::uint8_t>(*id));
        } else {
            writer.writeU8(0);
        }
    };
    const auto text = [&](const std::string& value) {
        if (value.find('\n') != std::string::npos || value.size() > 65535) {
            throw std::invalid_argument("Widget text exceeds native string limits");
        }
        writer.writeTerminatedString(value, 10);
    };
    const auto actions = [&] {
        if (!widget.actions.empty() && widget.actions.size() != 5) {
            throw std::invalid_argument("Inventory widgets have five action slots");
        }
        for (std::size_t index = 0; index < 5; ++index) {
            text(widget.actions.empty() ? std::string{} : widget.actions[index]);
        }
    };
    const auto textSettings = [&] {
        writer.writeU8(widget.centeredText);
        writer.writeU8(widget.fontId);
        writer.writeU8(widget.textShadow);
    };
    const auto colours = [&] {
        writer.writeU32(widget.color);
        writer.writeU32(widget.secondaryColor);
        writer.writeU32(widget.hoverColor);
        writer.writeU32(widget.secondaryHoverColor);
    };

    writer.writeU8(widget.type);
    writer.writeU8(widget.actionType);
    writer.writeU16(widget.contentType);
    writer.writeU16(widget.width);
    writer.writeU16(widget.height);
    writer.writeU8(widget.opacity);
    reference(widget.hoverId);
    byteCount(widget.conditions.size());
    for (const auto& condition : widget.conditions) {
        writer.writeU8(condition.comparison);
        writer.writeU16(condition.value);
    }
    byteCount(widget.scripts.size());
    for (const auto& script : widget.scripts) {
        wordCount(script.instructions.size());
        for (const auto instruction : script.instructions) {
            if (instruction < -1 || instruction > 65534) throw std::invalid_argument("Invalid native widget instruction");
            writer.writeU16(static_cast<std::uint16_t>(instruction));
        }
    }

    switch (widget.type) {
    case 0:
        writer.writeU16(widget.scrollHeight);
        writer.writeU8(widget.hidden);
        wordCount(widget.children.size());
        for (const auto& child : widget.children) {
            writer.writeU16(child.id);
            writer.writeI16(child.x);
            writer.writeI16(child.y);
        }
        break;
    case 1:
        writer.writeU16(widget.legacyTextValue);
        writer.writeU8(widget.legacyTextFlag);
        textSettings();
        writer.writeU32(widget.color);
        break;
    case 2: {
        writer.writeU8(widget.inventorySwap);
        writer.writeU8(widget.inventoryInterface);
        writer.writeU8(widget.inventoryUsable);
        writer.writeU8(widget.inventoryReplace);
        writer.writeU8(widget.inventoryPaddingX);
        writer.writeU8(widget.inventoryPaddingY);
        std::array<const WidgetSpriteSlot*, 20> sprites{};
        for (const auto& sprite : widget.inventorySprites) {
            if (sprite.slot >= sprites.size() || sprites[sprite.slot]) {
                throw std::invalid_argument("Invalid or duplicate native widget sprite slot");
            }
            sprites[sprite.slot] = &sprite;
        }
        for (const auto* sprite : sprites) {
            writer.writeU8(sprite != nullptr);
            if (sprite) {
                writer.writeI16(sprite->x);
                writer.writeI16(sprite->y);
                text(sprite->sprite);
            }
        }
        actions();
        break;
    }
    case 3:
        writer.writeU8(widget.filled);
        colours();
        break;
    case 4:
        textSettings();
        text(widget.text);
        text(widget.secondaryText);
        colours();
        break;
    case 5:
        text(widget.sprite);
        text(widget.secondarySprite);
        break;
    case 6:
        reference(widget.modelId);
        reference(widget.secondaryModelId);
        reference(widget.animationId);
        reference(widget.secondaryAnimationId);
        writer.writeU16(widget.modelZoom);
        writer.writeU16(widget.modelRotationX);
        writer.writeU16(widget.modelRotationY);
        break;
    case 7:
        textSettings();
        writer.writeU32(widget.color);
        writer.writeI16(widget.itemPaddingX);
        writer.writeI16(widget.itemPaddingY);
        writer.writeU8(widget.inventoryInterface);
        actions();
        break;
    case 8:
        text(widget.text);
        break;
    default:
        throw std::invalid_argument("Unknown native widget type");
    }

    if (widget.actionType == 2 || widget.type == 2) {
        text(widget.selectedAction);
        text(widget.spellName);
        writer.writeU16(widget.spellTargets);
    }
    if (widget.actionType == 1 || widget.actionType == 4 || widget.actionType == 5 || widget.actionType == 6) {
        text(widget.tooltip);
    }

    // Use the same decoder to reject populated fields outside this widget's
    // wire variant, while allowing the decoder's documented implied defaults.
    binary::ByteWriter test({0, 1, 0, 0});
    test.writeBytes(writer.data());
    auto actual = WidgetDecoder{}.decode(test.data()).records.front().definition;
    auto expected = widget;
    actual.id = expected.id;
    actual.parentId = expected.parentId;
    if (expected.type == 2 || expected.type == 7) {
        if (expected.actions.empty()) expected.actions = actual.actions;
    }
    if (expected.tooltip.empty()) expected.tooltip = actual.tooltip;
    if (actual != expected) throw std::invalid_argument("Widget fields cannot be represented by the selected type");
    return writer.takeData();
}

}
