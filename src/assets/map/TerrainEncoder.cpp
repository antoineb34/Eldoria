#include "map/TerrainEncoder.h"

#include <stdexcept>
#include <string>

#include "binary/ByteReader.h"
#include "binary/ByteWriter.h"
#include "map/TerrainDecoder.h"
#include "map/TerrainHeight.h"

namespace eld::map {

using eld::region::RegionData;

namespace {

constexpr auto PlaneArea = RegionData::Size * RegionData::Size;

int lowerHeight(const RegionData& terrain, std::size_t index)
{
    return index < PlaneArea ? 0 : terrain.tiles[index - PlaneArea].height;
}

std::invalid_argument invalidField(const char* field, std::uint16_t regionId, std::size_t index)
{
    return std::invalid_argument("Unencodable terrain " + std::string(field) + " in region " +
                                 std::to_string(regionId) + " at tile ordinal " + std::to_string(index));
}

void validateFields(const RegionData::Tile& tile, std::uint16_t regionId, std::size_t index)
{
    if (tile.underlay > 174) throw invalidField("underlay", regionId, index);
    if (tile.flags > 32) throw invalidField("flags", regionId, index);
    if (tile.shape >= 12 || tile.rotation >= 4) {
        throw invalidField("overlay", regionId, index);
    }
}

void writeUnderlay(eld::binary::ByteWriter& writer, const RegionData::Tile& tile)
{
    if (tile.underlay) writer.writeU8(81 + tile.underlay);
}

void writeOverlay(eld::binary::ByteWriter& writer, const RegionData::Tile& tile)
{
    if (tile.overlay || tile.shape || tile.rotation) {
        writer.writeU8(2 + 4 * tile.shape + tile.rotation);
        writer.writeU8(tile.overlay);
    }
}

void writeFlags(eld::binary::ByteWriter& writer, const RegionData::Tile& tile)
{
    if (tile.flags) writer.writeU8(49 + tile.flags);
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

std::vector<std::uint8_t> TerrainEncoder::encode(const RegionData& terrain) const
{
    eld::binary::ByteWriter writer;
    for (std::size_t index = 0; index < RegionData::TileCount; ++index) {
        const auto& tile = terrain.tiles[index];
        validateFields(tile, terrain.id, index);
        writeUnderlay(writer, tile);
        writeOverlay(writer, tile);
        writeFlags(writer, tile);

        const int lower = lowerHeight(terrain, index);
        const int implicit = index < PlaneArea
            ? detail::generatedTerrainHeight(terrain.id, index / RegionData::Size,
                                             index % RegionData::Size)
            : lower - detail::DefaultPlaneStep;
        if (tile.height == implicit) {
            writer.writeU8(0);
        } else {
            writeExplicitHeight(writer, tile.height, lower, terrain.id, index);
        }
    }
    return writer.takeData();
}

std::vector<std::uint8_t> TerrainEncoder::encode(
    std::span<const std::uint8_t> original, const RegionData& edited) const
{
    const auto baseline = TerrainDecoder{}.decode(original, edited.id);
    eld::binary::ByteReader reader(original);
    eld::binary::ByteWriter writer;
    for (std::size_t index = 0; index < RegionData::TileCount; ++index) {
        const auto& before = baseline.tiles[index];
        const auto& after = edited.tiles[index];
        const int lowerBefore = lowerHeight(baseline, index);
        const int lowerAfter = lowerHeight(edited, index);
        const bool heightChanged = std::int64_t{lowerBefore} - before.height !=
                                   std::int64_t{lowerAfter} - after.height;
        const bool overlayChanged = before.overlay != after.overlay ||
                                    before.shape != after.shape ||
                                    before.rotation != after.rotation;
        const bool underlayChanged = before.underlay != after.underlay;
        const bool flagsChanged = before.flags != after.flags;
        validateFields(after, edited.id, index);
        for (;;) {
            const auto opcode = reader.readU8();
            if (opcode < 2) {
                const auto oldStep = opcode == 1 ? reader.readU8() : 0;
                if (underlayChanged) writeUnderlay(writer, after);
                if (overlayChanged) writeOverlay(writer, after);
                if (flagsChanged) writeFlags(writer, after);
                if (heightChanged) {
                    writeExplicitHeight(writer, after.height, lowerAfter, edited.id, index);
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
