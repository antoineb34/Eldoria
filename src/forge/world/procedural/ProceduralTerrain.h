#pragma once

#include <functional>

#include "graphics/image/RgbaImage.h"
#include "world/procedural/ProceduralCommands.h"
#include "world/terrain/TerrainEditing.h"

namespace eld::forge {

using ElevationSampler = std::function<int(world::TerrainLayerPosition)>;

TerrainStroke profileStroke(const TerrainProfile& profile, const ElevationSampler& sample);
TerrainStroke corridorStroke(const GradeCorridor& corridor, TerrainPaint paint, const ElevationSampler& sample);
TerrainStroke heightmapStroke(const StampHeightmap& map);
std::vector<world::TerrainLayerPosition> selectLayout(const SelectLayoutMask& mask);

std::size_t layoutAreaSize(const WorldArea& area);
LayoutPoint worldRasterSample(const WorldArea& area, int column, int row, bool corner);
StampHeightmap importHeightmap(const graphics::RgbaImage& image, int x, int y, int plane, int zeroTicks);
enum class LayoutMaskChannel { Alpha, Grayscale };

SelectLayoutMask importLayoutMask(const graphics::RgbaImage& image, int x, int y, int plane,
                                  std::uint8_t threshold, std::string name,
                                  LayoutMaskChannel channel = LayoutMaskChannel::Alpha);
graphics::RgbaImage exportHeightmap(const WorldArea& area, int zeroTicks, const ElevationSampler& sample);

}
