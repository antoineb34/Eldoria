#include "definition/item/ItemEncoder.h"

#include "definition/DefinitionRecordWriter.h"

namespace eld::item {

std::vector<std::uint8_t> ItemEncoder::encode(const ItemDefinition& value) const {
    using Writer = definition::DefinitionRecordWriter;
    Writer writer("Item");
    writer.idField(1, value.inventoryModelId);
    writer.text(2, value.name, "null");
    writer.text(3, value.description);
    writer.field<&Writer::writeU16>(4, value.zoom, std::uint16_t{2000});
    writer.field<&Writer::writeU16>(5, value.rotationX, std::uint16_t{0});
    writer.field<&Writer::writeU16>(6, value.rotationY, std::uint16_t{0});
    writer.field<&Writer::writeI16>(7, value.offsetX, std::int16_t{0});
    writer.field<&Writer::writeI16>(8, value.offsetY, std::int16_t{0});
    writer.field<&Writer::writeU16>(10, value.opcode10Value);
    writer.flag(11, value.stackable);
    writer.field<&Writer::writeU32>(12, value.value, std::uint32_t{1});

    const auto wearPosition = [&](std::uint8_t opcode, std::optional<ItemWearPosition> position) {
        if (!position) return;
        if (*position > ItemWearPosition::Quiver) writer.fail("wear position is outside the valid slots");
        writer.writeU8(opcode);
        writer.writeU8(static_cast<std::uint8_t>(*position));
    };
    wearPosition(13, value.wearPosition);
    wearPosition(14, value.wearPosition2);
    writer.flag(16, value.membersOnly);

    const auto firstWearModel = [&](std::uint8_t opcode, std::optional<std::uint16_t> model, std::int8_t offset) {
        if (model || offset != 0) {
            writer.writeU8(opcode);
            writer.optionalId(model);
            writer.writeI8(offset);
        }
    };
    firstWearModel(23, value.maleModelIds[0], value.maleModelOffset);
    writer.idField(24, value.maleModelIds[1]);
    firstWearModel(25, value.femaleModelIds[0], value.femaleModelOffset);
    writer.idField(26, value.femaleModelIds[1]);
    wearPosition(27, value.wearPosition3);

    for (std::size_t index = 0; index < value.groundActions.size(); ++index) {
        if (value.groundActions[index] == "hidden") writer.fail("ground action uses the reserved string 'hidden'");
        writer.text(static_cast<std::uint8_t>(30 + index), value.groundActions[index]);
        writer.text(static_cast<std::uint8_t>(35 + index), value.inventoryActions[index]);
    }
    if (!value.recolors.empty()) {
        writer.writeU8(40);
        writer.count(value.recolors.size());
        for (const auto& recolor : value.recolors) {
            writer.writeU16(recolor.source);
            writer.writeU16(recolor.destination);
        }
    }

    writer.idField(78, value.maleModelIds[2]);
    writer.idField(79, value.femaleModelIds[2]);
    writer.idField(90, value.maleHeadModelIds[0]);
    writer.idField(91, value.femaleHeadModelIds[0]);
    writer.idField(92, value.maleHeadModelIds[1]);
    writer.idField(93, value.femaleHeadModelIds[1]);
    writer.field<&Writer::writeU16>(95, value.rotationZ, std::uint16_t{0});
    writer.idField(97, value.noteItemId);
    writer.idField(98, value.noteTemplateId);

    for (std::size_t index = 0; index < value.stackVariants.size(); ++index) {
        const auto& variant = value.stackVariants[index];
        if (variant.itemId || variant.amount != 0) {
            writer.writeU8(static_cast<std::uint8_t>(100 + index));
            writer.optionalId(variant.itemId);
            writer.writeU16(variant.amount);
        }
    }
    writer.field<&Writer::writeU16>(110, value.scaleX, std::uint16_t{128});
    writer.field<&Writer::writeU16>(111, value.scaleY, std::uint16_t{128});
    writer.field<&Writer::writeU16>(112, value.scaleZ, std::uint16_t{128});
    writer.field<&Writer::writeI8>(113, value.ambient, std::int8_t{0});
    writer.field<&Writer::writeI8>(114, value.contrast, std::int8_t{0});
    writer.field<&Writer::writeU8>(115, value.team, std::uint8_t{0});
    return writer.finish();
}

}
