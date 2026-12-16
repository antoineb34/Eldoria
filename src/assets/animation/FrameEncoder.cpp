#include "animation/FrameEncoder.h"

#include <bitset>
#include <cstddef>
#include <limits>
#include <stdexcept>
#include <string>

#include "binary/ByteWriter.h"

namespace eld::assets::animation {
namespace {

using eld::binary::ByteWriter;

constexpr auto MaxU8 = std::numeric_limits<std::uint8_t>::max();
constexpr auto MaxU16 = std::numeric_limits<std::uint16_t>::max();
constexpr std::size_t FrameHeaderSize = 3;

void writeTransform(ByteWriter& flags, ByteWriter& values, const FrameTransform& transform,
                    TransformType type, std::uint16_t frameId) {
    const int baseline = type == TransformType::Scale ? 128 : 0;
    const bool writeY = transform.y != baseline;
    const bool writeZ = transform.z != baseline;
    // A zero mask means the slot is absent. Keep even a default-valued explicit transform.
    const bool writeX = transform.x != baseline || (!writeY && !writeZ);
    flags.writeU8((writeX ? 1 : 0) | (writeY ? 2 : 0) | (writeZ ? 4 : 0));
    try {
        if (writeX) {
            values.writeSignedSmart(transform.x);
        }
        if (writeY) {
            values.writeSignedSmart(transform.y);
        }
        if (writeZ) {
            values.writeSignedSmart(transform.z);
        }
    } catch (const std::out_of_range&) {
        throw std::invalid_argument("Animation frame " + std::to_string(frameId) +
            " transform at slot " + std::to_string(transform.slot) + " exceeds signed-smart range");
    }
}

}

std::vector<std::uint8_t> FrameEncoder::encode(const FrameSet& data) const {
    if (data.frames.size() > MaxU16 / FrameHeaderSize) {
        throw std::invalid_argument("Animation frame headers exceed the 16-bit stream length");
    }
    if (data.skeleton.slots.size() > MaxU8) {
        throw std::invalid_argument("Animation skeleton exceeds the 8-bit slot count");
    }

    ByteWriter payload;
    payload.writeU16(static_cast<std::uint16_t>(data.frames.size()));
    ByteWriter flags;
    ByteWriter values;
    ByteWriter delays(data.frames.size());
    std::bitset<static_cast<std::size_t>(MaxU16) + 1> frameIds;

    for (const auto& frame : data.frames) {
        if (frameIds.test(frame.id)) {
            throw std::invalid_argument("Duplicate animation frame " + std::to_string(frame.id));
        }
        frameIds.set(frame.id);

        std::size_t slotCount = 0;
        for (const auto& transform : frame.transforms) {
            if (transform.slot < slotCount || transform.slot >= data.skeleton.slots.size()) {
                throw std::invalid_argument("Animation frame " + std::to_string(frame.id) +
                    " has an out-of-order, duplicate or invalid skeleton slot " + std::to_string(transform.slot));
            }
            flags.resize(flags.size() + (transform.slot - slotCount), 0);
            writeTransform(flags, values, transform, data.skeleton.slots[transform.slot].type, frame.id);
            slotCount = static_cast<std::size_t>(transform.slot) + 1;
        }
        if (flags.size() > MaxU16 || values.size() > MaxU16) {
            throw std::invalid_argument("Animation frame flag or value stream exceeds the 16-bit length");
        }

        payload.writeU16(frame.id);
        payload.writeU8(static_cast<std::uint8_t>(slotCount));
        delays.writeU8(frame.delay);
    }

    payload.writeBytes(flags.data());
    payload.writeBytes(values.data());
    payload.writeBytes(delays.data());

    payload.writeU8(static_cast<std::uint8_t>(data.skeleton.slots.size()));
    for (const auto& slot : data.skeleton.slots) {
        if (slot.type > TransformType::Alpha) {
            throw std::invalid_argument("Animation skeleton contains an unsupported transform type");
        }
        payload.writeU8(static_cast<std::uint8_t>(slot.type));
    }
    for (const auto& slot : data.skeleton.slots) {
        if (slot.groups.size() > MaxU8) {
            throw std::invalid_argument("Animation skeleton slot exceeds the 8-bit group count");
        }
        payload.writeU8(static_cast<std::uint8_t>(slot.groups.size()));
        payload.writeBytes(slot.groups);
    }

    payload.writeU16(static_cast<std::uint16_t>(data.frames.size() * FrameHeaderSize));
    payload.writeU16(static_cast<std::uint16_t>(flags.size()));
    payload.writeU16(static_cast<std::uint16_t>(values.size()));
    payload.writeU16(static_cast<std::uint16_t>(delays.size()));
    return payload.takeData();
}

}
