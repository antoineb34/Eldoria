#pragma once

#include "render/model/ModelResource.h"

namespace eld::graphics {

// Compact equal vertex attributes while preserving the index stream's length and order.
void deduplicateVertices(eld::render::RenderMesh& mesh);

}
