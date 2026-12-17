#pragma once

#include "world/terrain/TerrainEditing.h"

namespace eld::elforge {
using forge::EditGeneration;
using forge::TerrainDab;
using forge::TerrainBrush;
using forge::TerrainStroke;
using forge::TerrainBrushOperation;

// Samples an input polyline at fixed world-space distances, independent of
// pointer event frequency. The first dab is always at the press location.
class TerrainStrokeGesture {
public:
    void begin(EditGeneration generation, int sourcePlane, const TerrainBrush& brush, TerrainDab start);
    void move(TerrainDab point);
    void suspend() { cursor_.reset(); }
    void cancel() { stroke_.reset(); }
    const std::optional<TerrainStroke>& stroke() const { return stroke_; }

private:
    std::optional<TerrainStroke> stroke_;
    std::optional<TerrainDab> cursor_;
    double spacing_ = 0;
    double toNext_ = 0;
};

} // namespace eld::elforge
