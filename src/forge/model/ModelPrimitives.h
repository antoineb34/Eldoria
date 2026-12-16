#pragma once

#include "ModelCommand.h"

namespace eld::forge {
ModelCommandResult createPrimitive(graphics::ModelDocument& document, const CreatePrimitive& request);
}
