#pragma once

#include <span>
#include <utility>

#include "world/procedural/ProceduralCommands.h"

namespace eld::forge {

struct LayoutProjection {
    std::size_t segment;
    double fraction;
    double distance;
};

bool validLayoutPoint(LayoutPoint point);
void validateLayoutLine(std::span<const LayoutPoint> points, std::size_t minimum);
LayoutProjection projectLayoutLine(std::span<const LayoutPoint> points, LayoutPoint sample);
std::pair<int,int> rotateLayoutOffset(int east, int north, int turns);
double layoutNoise(double x, double y, unsigned wavelength, std::uint32_t seed);
double smoothWeight(double fraction);

}
