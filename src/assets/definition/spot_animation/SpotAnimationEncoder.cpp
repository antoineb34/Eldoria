#include "definition/spot_animation/SpotAnimationEncoder.h"

#include <cstddef>
#include <limits>
#include <stdexcept>

#include "binary/ByteWriter.h"

namespace eld::spot_animation {

std::vector<std::uint8_t> SpotAnimationEncoder::encode(const SpotAnimationDefinition& data) const {
    constexpr auto AbsentId = std::numeric_limits<std::uint16_t>::max();
    if (data.modelId == AbsentId || data.sequenceId == AbsentId) {
        throw std::invalid_argument("Spot animation model or sequence ID equals the native absent-ID sentinel");
    }

    const SpotAnimationDefinition defaults;
    eld::binary::ByteWriter writer;
    if (data.modelId) {
        writer.writeU8(1);
        writer.writeU16(*data.modelId);
    }
    if (data.sequenceId) {
        writer.writeU8(2);
        writer.writeU16(*data.sequenceId);
    }
    if (data.scaleX != defaults.scaleX) {
        writer.writeU8(4);
        writer.writeU16(data.scaleX);
    }
    if (data.scaleY != defaults.scaleY) {
        writer.writeU8(5);
        writer.writeU16(data.scaleY);
    }
    if (data.rotation != defaults.rotation) {
        writer.writeU8(6);
        writer.writeU16(data.rotation);
    }
    if (data.ambient != defaults.ambient) {
        writer.writeU8(7);
        writer.writeU8(data.ambient);
    }
    if (data.contrast != defaults.contrast) {
        writer.writeU8(8);
        writer.writeU8(data.contrast);
    }
    for (std::size_t i = 0; i < data.recolorSources.size(); ++i) {
        if (data.recolorSources[i]) {
            writer.writeU8(static_cast<std::uint8_t>(40 + i));
            writer.writeU16(*data.recolorSources[i]);
        }
    }
    for (std::size_t i = 0; i < data.recolorDestinations.size(); ++i) {
        if (data.recolorDestinations[i]) {
            writer.writeU8(static_cast<std::uint8_t>(50 + i));
            writer.writeU16(*data.recolorDestinations[i]);
        }
    }
    writer.writeU8(0);
    return writer.takeData();
}

}
