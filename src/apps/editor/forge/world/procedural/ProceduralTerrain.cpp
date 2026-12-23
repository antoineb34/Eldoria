#include "world/procedural/ProceduralTerrain.h"
#include "world/procedural/LayoutGeometry.h"

#include <algorithm>
#include <cmath>

#include "session/Validation.h"

namespace eld::forge {
namespace {

constexpr int MaxElevationTicks = 4*255;
constexpr std::string_view Hex = "0123456789abcdef";

void checkHeight(int value) {
    if (value < 0 || value > MaxElevationTicks) throw ForgeError(ErrorKind::Operation, "Height ticks must be in 0..1020");
}

int roundedElevation(double value, world::TerrainLayerPosition at) {
    if (!std::isfinite(value) || value <= -.5 || value >= MaxElevationTicks+.5) {
        throw ForgeError(ErrorKind::Operation, "Generated elevation exceeds 0..1020 ticks at " +
                         std::to_string(at.x) + "," + std::to_string(at.y) + "," + std::to_string(at.sourcePlane));
    }
    return static_cast<int>(std::lround(value));
}

template<class Visit>
void eachSample(const WorldArea& area, Visit visit) {
    layoutAreaSize(area);
    for (int row=0; row<area.height; ++row) {
        for (int column=0; column<area.width; ++column) {
            const world::TerrainLayerPosition at{area.x+column,area.y+area.height-1-row,area.plane};
            visit(at,std::size_t(row)*area.width+column);
        }
    }
}

WorldArea imageArea(const graphics::RgbaImage& image, int x, int y, int plane) {
    if (!image.width || !image.height || image.width > 16384 || image.height > 16384 ||
        image.pixels.size() != std::size_t(image.width)*image.height) {
        throw ForgeError(ErrorKind::Recipe, "Raster dimensions or pixels are invalid");
    }
    const WorldArea area{x,y,static_cast<int>(image.width),static_cast<int>(image.height),plane};
    layoutAreaSize(area);
    return area;
}

}

std::size_t layoutAreaSize(const WorldArea& area) {
    if (area.x < 0 || area.x >= 16384 || area.y < 0 || area.y >= 16384 ||
        area.width <= 0 || area.width > 16384-area.x || area.height <= 0 ||
        area.height > 16384-area.y || area.plane < 0 || area.plane > 3 ||
        std::size_t(area.width)*area.height > 65536) {
        throw ForgeError(ErrorKind::Selection,"Layout area needs valid bounds and at most 65536 samples");
    }
    return std::size_t(area.width)*area.height;
}

LayoutPoint worldRasterSample(const WorldArea& area, int column, int row, bool corner) {
    layoutAreaSize(area);
    if (column < 0 || row < 0 || column >= area.width || row >= area.height) {
        throw ForgeError(ErrorKind::Selection,"Reference pixel lies outside the raster");
    }
    const double offset = corner ? 0. : .5;
    return {area.x+column+offset,area.y+area.height-1-row+offset};
}

TerrainStroke profileStroke(const TerrainProfile& item, const ElevationSampler& sample) {
    if (item.features.size() > 64 || !(item.blendTiles >= 0 && item.blendTiles <= 64) ||
        (!item.baseTicks && item.features.empty() && !item.noise)) {
        throw ForgeError(ErrorKind::Recipe,"Terrain profile needs a base, features or noise; blend must be 0..64 tiles");
    }
    if (item.baseTicks) checkHeight(*item.baseTicks);
    for (const auto& feature : item.features) {
        if (!validLayoutPoint(feature.center) || !(feature.eastRadius > 0 && feature.eastRadius <= 256) ||
            !(feature.northRadius > 0 && feature.northRadius <= 256) ||
            feature.deltaTicks < -255 || feature.deltaTicks > 255) {
            throw ForgeError(ErrorKind::Recipe,"Terrain features need bounded centers, radii in (0,256], and signed ticks in -255..255");
        }
    }
    if (item.noise && (item.noise->wavelength < 2 || item.noise->wavelength > 256 ||
        item.noise->amplitudeTicks > 255 || item.noise->octaves < 1 || item.noise->octaves > 4)) {
        throw ForgeError(ErrorKind::Recipe,"Noise wavelength must be 2..256 tiles, amplitude 0..255 ticks and octaves 1..4");
    }
    TerrainStroke stroke{.sourcePlane=item.area.plane};
    eachSample(item.area,[&](const auto at, std::size_t) {
        const auto before = sample(at);
        double next = item.baseTicks.value_or(before);
        for (const auto& feature : item.features) {
            const auto distance = std::hypot((at.x-feature.center.x)/feature.eastRadius,
                                             (at.y-feature.center.y)/feature.northRadius);
            next += feature.deltaTicks*smoothWeight(1-distance);
        }
        if (item.noise) {
            auto wavelength = item.noise->wavelength;
            double amplitude = item.noise->amplitudeTicks;
            for (unsigned octave=0; octave<item.noise->octaves; ++octave) {
                next += amplitude*(2*layoutNoise(at.x,at.y,wavelength,item.noise->seed + octave*0x9e3779b9u)-1);
                amplitude *= .5;
                wavelength = std::max(1u,wavelength/2);
            }
        }
        if (item.blendTiles) {
            const auto edge = std::min({at.x-item.area.x, at.y-item.area.y,
                item.area.x+item.area.width-1-at.x, item.area.y+item.area.height-1-at.y});
            next = std::lerp(double(before),next,smoothWeight(edge/item.blendTiles));
        }
        const auto ticks = roundedElevation(next,at);
        if (before != ticks) stroke.heights.push_back({at,ticks});
    });
    return stroke;
}

TerrainStroke corridorStroke(const GradeCorridor& item, TerrainPaint paint, const ElevationSampler& sample) {
    if (!(item.halfWidth >= .5 && item.halfWidth <= 32) || !(item.shoulder >= 0 && item.shoulder <= 32)) {
        throw ForgeError(ErrorKind::Recipe,"Corridor half_width must be .5..32 tiles and shoulder 0..32 tiles");
    }
    std::vector<LayoutPoint> points;
    for (const auto& control : item.line) {
        checkHeight(control.heightTicks);
        points.push_back(control.center);
    }
    validateLayoutLine(points,1);
    TerrainStroke stroke{.sourcePlane=item.area.plane};
    eachSample(item.area,[&](const auto at, std::size_t) {
        const auto nearest = projectLayoutLine(points,{double(at.x),double(at.y)});
        if (nearest.distance <= item.halfWidth+item.shoulder) {
            const auto before = sample(at);
            const auto start = item.line[nearest.segment].heightTicks;
            const auto end = item.line[std::min(nearest.segment+1,item.line.size()-1)].heightTicks;
            const auto grade = std::lerp(double(start),double(end),nearest.fraction);
            const auto blend = nearest.distance <= item.halfWidth ? 1. :
                smoothWeight(1-(nearest.distance-item.halfWidth)/item.shoulder);
            const auto ticks = roundedElevation(std::lerp(double(before),grade,blend),at);
            if (ticks != before) stroke.heights.push_back({at,ticks});
        }
        if ((item.underlay || item.overlay || item.solid) &&
            projectLayoutLine(points,{at.x+.5,at.y+.5}).distance <= item.halfWidth) {
            stroke.surfaces.push_back({at,paint,item.solid});
        }
    });
    return stroke;
}

TerrainStroke heightmapStroke(const StampHeightmap& map) {
    checkHeight(map.zeroTicks);
    if (map.samples.size() != layoutAreaSize(map.area)*2) {
        throw ForgeError(ErrorKind::Recipe,"Heightmap requires exactly one hex byte or '..' per sample");
    }
    TerrainStroke stroke{.sourcePlane=map.area.plane};
    eachSample(map.area,[&](const auto at, std::size_t i) {
        const auto value = std::string_view(map.samples).substr(i*2,2);
        if (value == "..") return;
        const auto high = Hex.find(value[0]), low = Hex.find(value[1]);
        if (high == Hex.npos || low == Hex.npos) throw ForgeError(ErrorKind::Recipe,"Heightmap sample needs lowercase hex or '..'");
        const int ticks = map.zeroTicks+static_cast<int>(high*16+low);
        checkHeight(ticks);
        stroke.heights.push_back({at,ticks});
    });
    return stroke;
}

std::vector<world::TerrainLayerPosition> selectLayout(const SelectLayoutMask& mask) {
    if (mask.name.empty() || mask.name.size()>128 || mask.bits.size()!=layoutAreaSize(mask.area)) {
        throw ForgeError(ErrorKind::Selection,"Mask needs a name and exactly one bit per tile");
    }
    std::vector<world::TerrainLayerPosition> selected;
    eachSample(mask.area,[&](const auto at, std::size_t i) {
        if (mask.bits[i] == '1') selected.push_back(at);
        else if (mask.bits[i] != '0') throw ForgeError(ErrorKind::Selection,"Layout mask values must be 0 or 1");
    });
    return selected;
}

StampHeightmap importHeightmap(const graphics::RgbaImage& im, int x, int y, int plane, int zeroTicks) {
    StampHeightmap result{imageArea(im,x,y,plane),zeroTicks,{}};
    checkHeight(zeroTicks);
    result.samples.reserve(im.pixels.size()*2);
    for (const auto pixel : im.pixels) {
        if (!pixel.alpha) { result.samples += ".."; continue; }
        if (pixel.alpha != 255 || pixel.red != pixel.green || pixel.red != pixel.blue) {
            throw ForgeError(ErrorKind::Recipe,"Heightmap requires opaque grayscale or fully transparent pixels");
        }
        checkHeight(zeroTicks+pixel.red);
        result.samples.push_back(Hex[pixel.red >> 4]);
        result.samples.push_back(Hex[pixel.red & 15]);
    }
    return result;
}

SelectLayoutMask importLayoutMask(const graphics::RgbaImage& im, int x, int y, int plane,
                                  std::uint8_t threshold, std::string name, LayoutMaskChannel channel) {
    SelectLayoutMask result{imageArea(im,x,y,plane),std::move(name),{}};
    result.bits.reserve(im.pixels.size());
    if (!threshold) throw ForgeError(ErrorKind::Recipe,"Mask threshold must be at least 1");
    for (const auto pixel : im.pixels) {
        bool selected = pixel.alpha >= threshold;
        if (channel == LayoutMaskChannel::Grayscale) {
            if (pixel.alpha && (pixel.red != pixel.green || pixel.red != pixel.blue)) {
                throw ForgeError(ErrorKind::Recipe,"Grayscale mask requires single-channel color");
            }
            selected = pixel.alpha != 0 && pixel.red >= threshold;
        }
        result.bits.push_back(selected ? '1' : '0');
    }
    return result;
}

graphics::RgbaImage exportHeightmap(const WorldArea& area, int zeroTicks, const ElevationSampler& sample) {
    checkHeight(zeroTicks);
    graphics::RgbaImage image{static_cast<std::uint32_t>(area.width),static_cast<std::uint32_t>(area.height),
        std::vector<graphics::Rgba>(layoutAreaSize(area))};
    eachSample(area,[&](const auto at, std::size_t i) {
        const int value = sample(at)-zeroTicks;
        if (value < 0 || value > 255) throw ForgeError(ErrorKind::Target,"Elevation is outside the lossless PNG export range");
        const auto byte = static_cast<std::uint8_t>(value);
        image.pixels[i] = {byte,byte,byte,255};
    });
    return image;
}

}
