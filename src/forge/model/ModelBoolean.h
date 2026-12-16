#pragma once

#include "model/ModelCommand.h"

namespace eld::forge {

ModelCommandResult combineBoxSolids(graphics::ModelDocument& document, graphics::ModelElementId first,
                                    graphics::ModelElementId second, model_command::SolidOperation operation);

}
