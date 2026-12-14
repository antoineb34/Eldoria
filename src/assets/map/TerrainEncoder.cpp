#include "map/TerrainEncoder.h"

#include <stdexcept>
#include <string>

#include "binary/ByteReader.h"
#include "binary/ByteWriter.h"
#include "map/TerrainDecoder.h"

namespace eld::map {

std::optional<std::uint8_t> TerrainEncoder::explicitStep(int height, int lowerHeight)
{
    const auto delta = std::int64_t{lowerHeight} - height;
    if (delta < 0 || delta > 255 * 8 || delta % 8 != 0 || delta == 8) {
        return std::nullopt;
    }
    return static_cast<std::uint8_t>(delta / 8);
}

std::vector<std::uint8_t> TerrainEncoder::encode(
    std::span<const std::uint8_t> original, const TerrainData& edited, std::uint16_t regionId) const
{
    const auto baseline = TerrainDecoder{}.decode(original, regionId);
    eld::binary::ByteReader reader(original);
    eld::binary::ByteWriter writer;
    constexpr auto PlaneArea = RegionSize * RegionSize;
    for (std::size_t index = 0; index < RegionTileCount; ++index) {
        const auto& before = baseline[index];
        const auto& after = edited[index];
        const int lowerBefore = index < PlaneArea ? 0 : baseline[index - PlaneArea].height;
        const int lowerAfter = index < PlaneArea ? 0 : edited[index - PlaneArea].height;
        const bool heightChanged = std::int64_t{lowerBefore} - before.height !=
                                   std::int64_t{lowerAfter} - after.height;
        const bool overlayChanged = before.overlayId != after.overlayId ||
                                    before.overlayShape != after.overlayShape ||
                                    before.overlayRotation != after.overlayRotation;
        const bool underlayChanged = before.underlayId != after.underlayId;
        const bool flagsChanged = before.settings != after.settings;
        const auto invalid = [&](const char* field) {
            return std::invalid_argument("Unencodable terrain " + std::string(field) + " in region " +
                                         std::to_string(regionId) + " at tile ordinal " + std::to_string(index));
        };
        if (after.underlayId > 174) throw invalid("underlay");
        if (after.settings > 32) throw invalid("settings");
        if (after.overlayShape >= 12 || after.overlayRotation >= 4 ||
            (overlayChanged && !after.overlayId && (after.overlayShape || after.overlayRotation))) {
            throw invalid("overlay");
        }
        for (;;) {
            const auto opcode = reader.readU8();
            if (opcode < 2) {
                const auto oldStep = opcode == 1 ? reader.readU8() : 0;
                if (underlayChanged && after.underlayId) writer.writeU8(81 + after.underlayId);
                if (overlayChanged && after.overlayId) {
                    writer.writeU8(2 + 4 * after.overlayShape + after.overlayRotation);
                    writer.writeU8(after.overlayId);
                }
                if (flagsChanged && after.settings) writer.writeU8(49 + after.settings);
                if (heightChanged) {
                    const auto step = explicitStep(after.height, lowerAfter);
                    if (!step) throw invalid("height");
                    writer.writeU8(1);
                    writer.writeU8(*step);
                } else {
                    writer.writeU8(opcode);
                    if (opcode == 1) writer.writeU8(oldStep);
                }
                break;
            }
            if (opcode <= 49) {
                const auto id = reader.readU8();
                if (!overlayChanged) {
                    writer.writeU8(opcode);
                    writer.writeU8(id);
                }
            } else if (opcode <= 81 ? !flagsChanged : !underlayChanged) {
                writer.writeU8(opcode);
            }
        }
    }
    return writer.takeData();
}

} // namespace eld::map
