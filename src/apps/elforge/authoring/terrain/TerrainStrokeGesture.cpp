#include "TerrainStrokeGesture.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace eld::elforge {
using forge::EditGeneration;
using forge::TerrainDab;
using forge::TerrainBrush;
using forge::TerrainStroke;
using forge::TerrainBrushOperation;

void TerrainStrokeGesture::begin(EditGeneration generation, int sourcePlane,
                                 const TerrainBrush& brush, TerrainDab start)
{
    if (!std::isfinite(brush.radius) || brush.radius <= 0 || !std::isfinite(start.x) ||
        !std::isfinite(start.y) || sourcePlane < 0 || sourcePlane >= static_cast<int>(eld::assets::region::Region::LevelCount)) {
        throw std::invalid_argument("Invalid terrain stroke origin or radius");
    }
    stroke_ = TerrainStroke{generation, sourcePlane, brush, {start}};
    cursor_ = start;
    spacing_ = std::max(0.125, brush.radius * 0.25);
    toNext_ = spacing_;
}

void TerrainStrokeGesture::move(TerrainDab point)
{
    if (!stroke_ || !std::isfinite(point.x) || !std::isfinite(point.y)) {
        return;
    }
    if (!cursor_) {
        stroke_->dabs.push_back(point);
        cursor_ = point;
        toNext_ = spacing_;
        return;
    }
    const double dx = point.x - cursor_->x;
    const double dy = point.y - cursor_->y;
    const double length = std::hypot(dx, dy);
    if (length == 0) {
        return;
    }
    constexpr double tolerance = 1e-9;
    for (; toNext_ <= length + tolerance; toNext_ += spacing_) {
        const auto fraction = std::min(1.0, toNext_ / length);
        stroke_->dabs.push_back({cursor_->x + dx * fraction, cursor_->y + dy * fraction});
    }
    toNext_ -= length;
    cursor_ = point;
}

} // namespace eld::elforge
