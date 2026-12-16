#pragma once

#include <map>

#include "model/ModelCommand.h"

namespace eld::forge {

struct ModelSelection {
    GeometryId mesh;
    ElementKind kind;
    std::vector<GeometryId> ids;
};

struct ModelDraft {
    graphics::ModelDocument document;
    std::map<std::string, ModelSelection, std::less<>> selections;
};

}
