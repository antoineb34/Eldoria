#pragma once

#include <array>
#include <cstddef>
#include <vector>

#include "ModelDocument.h"

namespace eld::graphics {

// Indices refer to the original face's ordered corners.
std::vector<std::array<std::size_t, 3>> triangulateFace(const model_document::Mesh& mesh,
                                                        const model_document::Face& face);

}
