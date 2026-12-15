#include "message_animation/MessageAnimationEncoder.h"

#include "binary/ByteWriter.h"

namespace eld::message_animation {

std::vector<std::uint8_t> MessageAnimationEncoder::encode(const MessageAnimationData&) const {
    eld::binary::ByteWriter writer(1);
    writer.writeU8(0);
    return writer.takeData();
}

}
