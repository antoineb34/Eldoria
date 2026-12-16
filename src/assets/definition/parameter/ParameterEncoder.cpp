#include "definition/parameter/ParameterEncoder.h"

#include "definition/DefinitionRecordWriter.h"

namespace eld::parameter {

std::vector<std::uint8_t> ParameterEncoder::encode(const ParameterDefinition& value) const {
    using Writer = definition::DefinitionRecordWriter;
    Writer writer("Parameter");
    if (value.type) {
        writer.writeU8(1);
        writer.writeU8(static_cast<std::uint8_t>(*value.type));
    }
    writer.field<&Writer::writeI32>(2, value.defaultInteger, std::int32_t{0});
    writer.flag(4, !value.autoDisable);
    writer.text(5, value.defaultString);
    return writer.finish();
}

}
