#include "definition/sequence/SequenceEncoder.h"

#include <limits>
#include <stdexcept>

#include "binary/ByteWriter.h"

namespace eld::sequence {

std::vector<std::uint8_t> SequenceEncoder::encode(const SequenceDefinition& data) const {
    constexpr auto MaxU8 = std::numeric_limits<std::uint8_t>::max();
    constexpr auto AbsentId = std::numeric_limits<std::uint16_t>::max();
    if (data.frames.size() > MaxU8 || data.interleaveOrder.size() > MaxU8) {
        throw std::invalid_argument("Sequence frame or interleave table exceeds the 8-bit count");
    }
    if (data.shieldItemId == AbsentId || data.weaponItemId == AbsentId) {
        throw std::invalid_argument("Sequence hand item ID equals the native absent-ID sentinel");
    }

    const SequenceDefinition defaults;
    eld::binary::ByteWriter writer;
    if (!data.frames.empty()) {
        writer.writeU8(1);
        writer.writeU8(static_cast<std::uint8_t>(data.frames.size()));
        for (const auto& frame : data.frames) {
            if (frame.secondaryFrameId == AbsentId) {
                throw std::invalid_argument("Sequence secondary frame ID equals the native absent-ID sentinel");
            }
            writer.writeU16(frame.primaryFrameId);
            writer.writeU16(frame.secondaryFrameId.value_or(AbsentId));
            writer.writeU16(frame.duration);
        }
    }
    if (data.frameStep) {
        writer.writeU8(2);
        writer.writeU16(*data.frameStep);
    }
    if (!data.interleaveOrder.empty()) {
        writer.writeU8(3);
        writer.writeU8(static_cast<std::uint8_t>(data.interleaveOrder.size()));
        writer.writeBytes(data.interleaveOrder);
    }
    if (data.stretches) {
        writer.writeU8(4);
    }
    if (data.priority != defaults.priority) {
        writer.writeU8(5);
        writer.writeU8(data.priority);
    }
    if (data.shieldItemId) {
        writer.writeU8(6);
        writer.writeU16(*data.shieldItemId);
    }
    if (data.weaponItemId) {
        writer.writeU8(7);
        writer.writeU16(*data.weaponItemId);
    }
    if (data.maximumLoops != defaults.maximumLoops) {
        writer.writeU8(8);
        writer.writeU8(data.maximumLoops);
    }
    if (data.animatingPrecedence) {
        writer.writeU8(9);
        writer.writeU8(*data.animatingPrecedence);
    }
    if (data.walkingPrecedence) {
        writer.writeU8(10);
        writer.writeU8(*data.walkingPrecedence);
    }
    if (data.replayMode != defaults.replayMode) {
        writer.writeU8(11);
        writer.writeU8(data.replayMode);
    }
    if (data.packedData) {
        writer.writeU8(12);
        writer.writeU32(*data.packedData);
    }
    writer.writeU8(0);
    return writer.takeData();
}

}
