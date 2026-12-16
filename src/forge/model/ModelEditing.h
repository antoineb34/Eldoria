#pragma once

#include <map>

#include "ModelCommand.h"

namespace eld::forge {
using ModelResults = std::map<std::string, ModelCommandResult, std::less<>>;

ModelCommandResult applyModelAction(graphics::ModelDocument& document, const ModelAction& action,
                                    const ModelResults& results);
}
