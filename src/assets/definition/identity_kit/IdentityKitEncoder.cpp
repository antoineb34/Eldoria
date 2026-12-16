#include "definition/identity_kit/IdentityKitEncoder.h"

#include "definition/DefinitionRecordWriter.h"

namespace eld::identity_kit {

std::vector<std::uint8_t> IdentityKitEncoder::encode(const IdentityKitDefinition& value) const {
    using Writer = definition::DefinitionRecordWriter;
    Writer writer("IdentityKit");
    writer.field<&Writer::writeU8>(1, value.bodyPartId);
    if (!value.modelIds.empty()) {
        writer.writeU8(2);
        writer.count(value.modelIds.size());
        for (const auto id : value.modelIds) writer.writeU16(id);
    }
    writer.flag(3, !value.selectable);
    for (std::size_t index = 0; index < value.recolorSources.size(); ++index) {
        writer.field<&Writer::writeU16>(static_cast<std::uint8_t>(40 + index), value.recolorSources[index]);
        writer.field<&Writer::writeU16>(static_cast<std::uint8_t>(50 + index), value.recolorDestinations[index]);
    }
    for (std::size_t index = 0; index < value.headModelIds.size(); ++index) {
        writer.field<&Writer::writeU16>(static_cast<std::uint8_t>(60 + index), value.headModelIds[index]);
    }
    return writer.finish();
}

}
