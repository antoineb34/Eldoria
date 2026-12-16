#include "RegionEncoder.h"

#include <stdexcept>
#include <string>

#include "binary/ByteReader.h"
#include "binary/ByteWriter.h"
#include "region/RegionDecoder.h"
#include "region/TerrainHeight.h"

namespace eld::assets::region {
namespace {

constexpr auto PlaneArea = Region::Size * Region::Size;

int lowerHeight(const Region& terrain, std::size_t index)
{
    return index < PlaneArea ? 0 : terrain.tiles[index - PlaneArea].height;
}

std::invalid_argument invalidField(const char* field, std::uint16_t regionId, std::size_t index)
{
    return std::invalid_argument("Unencodable terrain " + std::string(field) + " in region " +
                                 std::to_string(regionId) + " at tile ordinal " + std::to_string(index));
}

void validateFields(const Region::Tile& tile, std::uint16_t regionId, std::size_t index)
{
    if (tile.underlay > 174) throw invalidField("underlay", regionId, index);
    if (tile.flags > 32) throw invalidField("flags", regionId, index);
    if (tile.shape >= 12 || tile.rotation >= 4) {
        throw invalidField("overlay", regionId, index);
    }
}

void writeUnderlay(eld::binary::ByteWriter& writer, const Region::Tile& tile)
{
    if (tile.underlay) writer.writeU8(81 + tile.underlay);
}

void writeOverlay(eld::binary::ByteWriter& writer, const Region::Tile& tile)
{
    if (tile.overlay || tile.shape || tile.rotation) {
        writer.writeU8(2 + 4 * tile.shape + tile.rotation);
        writer.writeU8(tile.overlay);
    }
}

void writeFlags(eld::binary::ByteWriter& writer, const Region::Tile& tile)
{
    if (tile.flags) writer.writeU8(49 + tile.flags);
}

void writeExplicitHeight(eld::binary::ByteWriter& writer, int height, int lower,
                         std::uint16_t regionId, std::size_t index)
{
    const auto step = explicitHeightStep(height, lower);
    if (!step) throw invalidField("height", regionId, index);
    writer.writeU8(1);
    writer.writeU8(*step);
}

std::vector<std::uint8_t> encodeTerrain(const Region& terrain)
{
    eld::binary::ByteWriter writer;
    for (std::size_t index = 0; index < Region::TileCount; ++index) {
        const auto& tile = terrain.tiles[index];
        validateFields(tile, terrain.id, index);
        writeUnderlay(writer, tile);
        writeOverlay(writer, tile);
        writeFlags(writer, tile);

        const int lower = lowerHeight(terrain, index);
        const int implicit = index < PlaneArea
            ? generatedTerrainHeight(terrain.id, index / Region::Size,
                                             index % Region::Size)
            : lower - DefaultPlaneStep;
        if (tile.height == implicit) {
            writer.writeU8(0);
        } else {
            writeExplicitHeight(writer, tile.height, lower, terrain.id, index);
        }
    }
    return writer.takeData();
}

std::vector<std::uint8_t> encodeTerrain(
    std::span<const std::uint8_t> original, const Region& baseline, const Region& edited)
{
    eld::binary::ByteReader reader(original);
    eld::binary::ByteWriter writer;
    for (std::size_t index = 0; index < Region::TileCount; ++index) {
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

std::vector<std::uint8_t>
encodeLocations(const std::vector<Region::Location>& spawns) {
  constexpr int MaxSmartDelta = 32767;
  static_assert(Region::TileCount <= MaxSmartDelta);

  eld::binary::ByteWriter writer;
  int objectId = -1;
  int packedLocation = 0;

  for (const auto& spawn : spawns) {
    if (spawn.level >= Region::LevelCount ||
        spawn.position.x < 0 || spawn.position.x >= Region::Size ||
        spawn.position.y < 0 || spawn.position.y >= Region::Size ||
        spawn.shape > 63 || spawn.rotation > 3) {
      throw std::invalid_argument("Object placement is outside the classic map range");
    }

    if (spawn.definitionId != objectId) {
      const int idDelta = spawn.definitionId - objectId;
      if (idDelta < 1 || idDelta > MaxSmartDelta) {
        throw std::invalid_argument("Object-id delta must be in [1, 32767]");
      }
      if (objectId >= 0) {
        writer.writeU8(0);
      }
      writer.writeUnsignedSmart(idDelta);
      objectId = spawn.definitionId;
      packedLocation = 0;
    }

    const int next = (spawn.level << 12) | (spawn.position.x << 6) | spawn.position.y;
    if (next < packedLocation) {
      throw std::invalid_argument("Object positions must be in native order within each ID");
    }
    writer.writeUnsignedSmart(next - packedLocation + 1);
    writer.writeU8(static_cast<std::uint8_t>((spawn.shape << 2) | spawn.rotation));
    packedLocation = next;
  }

  if (objectId >= 0) {
    writer.writeU8(0);
  }
  writer.writeU8(0);
  return writer.takeData();
}

}


RegionPayloads RegionEncoder::encode(const Region& region) const {
    return {
        encodeTerrain(region),
        encodeLocations(region.locations),
    };
}

RegionPayloads RegionEncoder::encode(
    std::span<const std::uint8_t> originalTerrain,
    const Region& region
) const {
    return {
        encodeTerrain(originalTerrain, RegionDecoder::decodeTerrain(originalTerrain, region.id), region),
        encodeLocations(region.locations),
    };
}

}
