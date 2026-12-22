#include "world/procedural/LayoutGeometry.h"

#include <algorithm>
#include <cmath>
#include <limits>

#include "session/Validation.h"

namespace eld::forge {

bool validLayoutPoint(LayoutPoint p) {
    return p.x >= 0 && p.y >= 0 && p.x < 16384 && p.y < 16384;
}

void validateLayoutLine(std::span<const LayoutPoint> points, std::size_t minimum) {
    if (points.size() < minimum || points.size() > 64 ||
        !std::ranges::all_of(points, validLayoutPoint)) {
        throw ForgeError(ErrorKind::Selection, "Layout line needs bounded east/north coordinates and at most 64 points");
    }
    for (std::size_t i=1; i<points.size(); ++i) {
        if (std::hypot(points[i].x-points[i-1].x,points[i].y-points[i-1].y) < .001) {
            throw ForgeError(ErrorKind::Selection, "Layout line has consecutive identical or near-identical points");
        }
    }
}

LayoutProjection projectLayoutLine(std::span<const LayoutPoint> points, LayoutPoint sample) {
    if (points.size() == 1) {
        return {0,0,std::hypot(points.front().x-sample.x, points.front().y-sample.y)};
    }
    LayoutProjection result{0,0,std::numeric_limits<double>::infinity()};
    for (std::size_t i=0; i+1<points.size(); ++i) {
        const auto a = points[i], b = points[i+1];
        const double dx = b.x-a.x, dy = b.y-a.y;
        const double fraction = std::clamp(((sample.x-a.x)*dx+(sample.y-a.y)*dy)/(dx*dx+dy*dy),0.,1.);
        const double distance = std::hypot(a.x+dx*fraction-sample.x,a.y+dy*fraction-sample.y);
        if (distance < result.distance) result = {i,fraction,distance};
    }
    return result;
}

std::pair<int,int> rotateLayoutOffset(int east, int north, int turns, std::pair<int,int> footprint) {
    const auto [width, length] = footprint;
    const int lastEast = east + width - 1;
    const int lastNorth = north + length - 1;
    switch (turns) {
    case 1: return {north,-lastEast};
    case 2: return {-lastEast,-lastNorth};
    case 3: return {-lastNorth,east};
    default: return {east,north};
    }
}

double smoothWeight(double f) {
    f = std::clamp(f,0.,1.);
    return f*f*(3-2*f);
}

double layoutNoise(double x, double y, unsigned wavelength, std::uint32_t seed) {
    const auto value = [seed](int east, int north) {
        auto hash = seed ^ (std::uint32_t(east)*0x9e3779b9u) ^ (std::uint32_t(north)*0x85ebca6bu);
        hash = (hash ^ (hash >> 16)) * 0x7feb352du;
        hash = (hash ^ (hash >> 15)) * 0x846ca68bu;
        hash ^= hash >> 16;
        return (hash & 0xffffu)/65535.;
    };
    const auto east = x/wavelength, north = y/wavelength;
    const auto ix = static_cast<int>(std::floor(east)), iy = static_cast<int>(std::floor(north));
    const auto u = smoothWeight(east-ix), v = smoothWeight(north-iy);
    return std::lerp(std::lerp(value(ix,iy),value(ix+1,iy),u),std::lerp(value(ix,iy+1),value(ix+1,iy+1),u),v);
}

}
