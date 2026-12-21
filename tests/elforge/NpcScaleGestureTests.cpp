#include "authoring/transform/NpcScaleGesture.h"

#include <limits>
#include <stdexcept>

using namespace eld::elforge;

static void require(bool condition) {
    if (!condition) throw std::runtime_error("NPC scale gesture regression");
}

int main() {
    const NpcScaleValues base{128, 192};
    require(scaleNpcAppearance(base, false, 2.f) == NpcScaleValues{256, 192});
    require(scaleNpcAppearance(base, true, .5f) == NpcScaleValues{128, 96});
    require(scaleNpcAppearance(base, false, 1.f) == base);
    require(scaleNpcAppearance(base, false, .00001f) == NpcScaleValues{1, 192});
    require(scaleNpcAppearance(base, true, 10000.f) == NpcScaleValues{128, 65535});
    require(scaleNpcAppearance(base, false, -1.f) == base);
    require(scaleNpcAppearance(base, true, std::numeric_limits<float>::quiet_NaN()) == base);
    require(scaleNpcAppearance(NpcScaleValues{0, 128}, false, 1.f) == NpcScaleValues{0, 128});
    // Factors always apply against the drag-start revision, not previous frames.
    require(scaleNpcAppearance(base, false, 1.5f) == NpcScaleValues{192, 192});
}
