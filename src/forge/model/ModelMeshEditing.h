#pragma once

#include "model/ModelCommand.h"

namespace eld::forge {

ModelCommandResult mergeModelMeshes(graphics::ModelDocument& document,
                                    const std::vector<ModelCommandResult>& targets);
ModelCommandResult separateModelMesh(graphics::ModelDocument& document, graphics::ModelElementId mesh);

}
