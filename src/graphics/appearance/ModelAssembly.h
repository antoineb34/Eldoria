#pragma once

#include "assets/model/Model.h"

namespace eld::graphics {

// Append an independent native part, retaining its vertex, face and texture basis order.
void appendModelPart(assets::model::Model& destination, const assets::model::Model& part);

}
