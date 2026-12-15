#include "map/TerrainEncoder.h"

#include <stdexcept>
#include <string>

#include "binary/ByteReader.h"
#include "binary/ByteWriter.h"
#include "map/TerrainDecoder.h"
#include "map/TerrainHeight.h"

namespace eld::map {

namespace {

constexpr auto PlaneArea = RegionSize * RegionSize;

int lowerHeight(const TerrainData& terrain, std::size_t index)
{
    return index < PlaneArea ? 0 : terrain[index - PlaneArea].height;
}

std::invalid_argument invalidField(const char* field, std::uint16_t regionId, std::size_t index)
{
    return std::invalid_argument("Unencodable terrain " + std::string(field) + " in region " +
                                 std::to_string(regionId) + " at tile ordinal " + std::to_string(index));
}

void validateFields(const MapTile& tile, std::uint16_t regionId, std::size_t index)
{
    if (tile.underlayId > 174) throw invalidField("underlay", regionId, index);
    if (tile.settings > 32) throw invalidField("settings", regionId, index);
    if (tile.overlayShape >= 12 || tile.overlayRotation >= 4) {
        throw invalidField("overlay", regionId, index);
    }
}

void writeUnderlay(eld::binary::ByteWriter& writer, const MapTile& tile)
{
    if (tile.underlayId) writer.writeU8(81 + tile.underlayId);
}

void writeOverlay(eld::binary::ByteWriter& writer, const MapTile& tile)
{
    if (tile.overlayId || tile.overlayShape || tile.overlayRotation) {
        writer.writeU8(2 + 4 * tile.overlayShape + tile.overlayRotation);
        writer.writeU8(tile.overlayId);
    }
}

void writeSettings(eld::binary::ByteWriter& writer, const MapTile& tile)
{
    if (tile.settings) writer.writeU8(49 + tile.settings);
}

void writeExplicitHeight(eld::binary::ByteWriter& writer, int height, int lower,
                         std::uint16_t regionId, std::size_t index)
{
    const auto step = TerrainEncoder::explicitStep(height, lower);
    if (!step) throw invalidField("height", regionId, index);
    writer.writeU8(1);
    writer.writeU8(*step);
}

} // namespace

std::optional<std::uint8_t> TerrainEncoder::explicitStep(int height, int lowerHeight)
{
    const auto delta = std::int64_t{lowerHeight} - height;
    if (delta < 0 || delta > 255 * detail::HeightScale || delta % detail::HeightScale != 0 ||
        delta == detail::HeightScale) {
        return std::nullopt;
    }
    return static_cast<std::uint8_t>(delta / detail::HeightScale);
}

std::vector<std::uint8_t> TerrainEncoder::encode(const TerrainData& terrain, std::uint16_t regionId) const
{
    eld::binary::ByteWriter writer;
    for (std::size_t index = 0; index < RegionTileCount; ++index) {
        const auto& tile = terrain[index];
        validateFields(tile, regionId, index);
        writeUnderlay(writer, tile);
        writeOverlay(writer, tile);
        writeSettings(writer, tile);

        const int lower = lowerHeight(terrain, index);
        const int implicit = index < PlaneArea
            ? detail::generatedTerrainHeight(regionId, index / RegionSize, index % RegionSize)
            : lower - detail::DefaultPlaneStep;
        if (tile.height == implicit) {
            writer.writeU8(0);
        } else {
            writeExplicitHeight(writer, tile.height, lower, regionId, index);
        }
    }
    return writer.takeData();
}

std::vector<std::uint8_t> TerrainEncoder::encode(
    std::span<const std::uint8_t> original, const TerrainData& edited, std::uint16_t regionId) const
{
    const auto baseline = TerrainDecoder{}.decode(original, regionId);
    eld::binary::ByteReader reader(original);
    eld::binary::ByteWriter writer;
    for (std::size_t index = 0; index < RegionTileCount; ++index) {
        const auto& before = baseline[index];
        const auto& after = edited[index];
        const int lowerBefore = lowerHeight(baseline, index);
        const int lowerAfter = lowerHeight(edited, index);
        const bool heightChanged = std::int64_t{lowerBefore} - before.height !=
                                   std::int64_t{lowerAfter} - after.height;
        const bool overlayChanged = before.overlayId != after.overlayId ||
                                    before.overlayShape != after.overlayShape ||
                                    before.overlayRotation != after.overlayRotation;
        const bool underlayChanged = before.underlayId != after.underlayId;
        const bool flagsChanged = before.settings != after.settings;
        validateFields(after, regionId, index);
        for (;;) {
            const auto opcode = reader.readU8();
            if (opcode < 2) {
                const auto oldStep = opcode == 1 ? reader.readU8() : 0;
                if (underlayChanged) writeUnderlay(writer, after);
                if (overlayChanged) writeOverlay(writer, after);
                if (flagsChanged) writeSettings(writer, after);
                if (heightChanged) {
                    writeExplicitHeight(writer, after.height, lowerAfter, regionId, index);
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
