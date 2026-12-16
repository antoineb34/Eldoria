#include "definition/npc/NpcEncoder.h"

#include "definition/DefinitionRecordWriter.h"

namespace eld::npc {

std::vector<std::uint8_t> NpcEncoder::encode(const NpcDefinition& value) const {
    using Writer = definition::DefinitionRecordWriter;
    Writer writer("Npc");
    const auto models = [&](std::uint8_t opcode, const std::vector<std::uint16_t>& ids) {
        if (!ids.empty()) {
            writer.writeU8(opcode);
            writer.count(ids.size());
            for (const auto id : ids) writer.writeU16(id);
        }
    };
    models(1, value.modelIds);
    writer.text(2, value.name, "null");
    writer.text(3, value.description);
    writer.field<&Writer::writeI8>(12, value.size, std::int8_t{1});
    writer.idField(13, value.idleAnimationId);
    if (value.turnAroundAnimationId || value.turnRightAnimationId || value.turnLeftAnimationId) {
        writer.writeU8(17);
        writer.optionalId(value.walkAnimationId);
        writer.optionalId(value.turnAroundAnimationId);
        writer.optionalId(value.turnRightAnimationId);
        writer.optionalId(value.turnLeftAnimationId);
    } else {
        writer.idField(14, value.walkAnimationId);
    }
    for (std::size_t index = 0; index < value.actions.size(); ++index) {
        if (value.actions[index] == "hidden") writer.fail("action uses the reserved string 'hidden'");
        writer.text(static_cast<std::uint8_t>(30 + index), value.actions[index]);
    }
    if (!value.recolors.empty()) {
        writer.writeU8(40);
        writer.count(value.recolors.size());
        for (const auto& recolor : value.recolors) {
            writer.writeU16(recolor.source);
            writer.writeU16(recolor.destination);
        }
    }
    models(60, value.headModelIds);
    for (std::size_t index = 0; index < value.additionalModelIds.size(); ++index) {
        writer.idField(static_cast<std::uint8_t>(90 + index), value.additionalModelIds[index]);
    }
    writer.flag(93, !value.visibleOnMinimap);
    writer.field<&Writer::writeU16>(95, value.combatLevel);
    writer.field<&Writer::writeU16>(97, value.scaleX, std::uint16_t{128});
    writer.field<&Writer::writeU16>(98, value.scaleY, std::uint16_t{128});
    writer.flag(99, value.renderPriority);
    writer.field<&Writer::writeI8>(100, value.ambient, std::int8_t{0});
    writer.field<&Writer::writeI8>(101, value.contrast, std::int8_t{0});
    writer.idField(102, value.headIconId);
    writer.field<&Writer::writeU16>(103, value.rotationSpeed, std::uint16_t{32});
    writer.flag(107, !value.clickable);

    if (value.morphIds.empty()) {
        if (value.morphVarbitId || value.morphVarpId || value.hasMorphFallback) {
            writer.fail("morph selector or fallback requires indexed entries");
        }
    } else {
        if (value.hasMorphFallback && value.morphIds.size() < 2) writer.fail("morph has no indexed entry");
        const auto indexedCount = value.morphIds.size() - (value.hasMorphFallback ? 1 : 0);
        writer.writeU8(value.hasMorphFallback ? 118 : 106);
        writer.optionalId(value.morphVarbitId);
        writer.optionalId(value.morphVarpId);
        if (value.hasMorphFallback) writer.optionalId(value.morphIds.back());
        writer.count(indexedCount - 1);
        for (std::size_t index = 0; index < indexedCount; ++index) writer.optionalId(value.morphIds[index]);
    }
    return writer.finish();
}

}
