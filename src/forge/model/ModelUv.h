#pragma once

#include "model/ModelCommand.h"

namespace eld::forge {

void projectUv(graphics::ModelDocument& document, const ModelSelection& selection, const model_command::ProjectUv& projection);
void unwrapUv(graphics::ModelDocument& document, const ModelSelection& selection);

}
