#include "definition/varbit/VarbitEncoder.h"

#include "definition/DefinitionRecordWriter.h"

namespace eld::varbit {

std::vector<std::uint8_t> VarbitEncoder::encode(const VarbitDefinition& value) const {
    using Writer = definition::DefinitionRecordWriter;
    Writer writer("Varbit");
    if (value.varpId) {
        writer.writeU8(1);
        writer.writeU16(*value.varpId);
        writer.writeU8(value.leastSignificantBit);
        writer.writeU8(value.mostSignificantBit);
    } else if (value.leastSignificantBit || value.mostSignificantBit) {
        writer.fail("bit bounds require a Varp ID");
    }
    writer.flag(2, value.tracked);
    writer.field<&Writer::writeU32>(3, value.opcode3Value);
    writer.field<&Writer::writeU32>(4, value.opcode4Value);
    writer.text(10, value.name);
    return writer.finish();
}

}
