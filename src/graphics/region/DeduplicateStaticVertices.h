#pragma once

#include "render/model/RenderModel.h"

namespace eld::graphics {

// Compact equal vertex attributes while preserving the index stream's length and order.
void deduplicateStaticVertices(eld::render::RenderMesh& mesh);

}
