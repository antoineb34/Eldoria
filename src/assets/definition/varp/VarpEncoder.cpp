#include "definition/varp/VarpEncoder.h"

#include "definition/DefinitionRecordWriter.h"

namespace eld::varp {

std::vector<std::uint8_t> VarpEncoder::encode(const VarpDefinition& value) const {
    using Writer = definition::DefinitionRecordWriter;
    Writer writer("Varp");
    writer.field<&Writer::writeU8>(1, value.opcode1Value);
    writer.field<&Writer::writeU8>(2, value.opcode2Value);
    writer.flag(3, value.tracked);
    writer.flag(4, !value.persistent);
    writer.field<&Writer::writeU16>(5, value.clientCode);
    writer.flag(6, value.opcode6Flag);
    writer.field<&Writer::writeU32>(7, value.opcode7Value);
    if (value.mode < -1 || value.mode > 2 || value.mode == 0 || (value.mode == 1 && !value.active)) {
        writer.fail("mode and active fields cannot be encoded together");
    }
    writer.flag(8, value.mode == 1);
    writer.text(10, value.name);
    writer.flag(11, value.active && value.mode != 1);
    writer.field<&Writer::writeU32>(12, value.opcode12Value);
    writer.flag(13, value.mode == 2);
    return writer.finish();
}

}
