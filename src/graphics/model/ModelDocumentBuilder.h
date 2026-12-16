#pragma once

#include "assets/model/Model.h"
#include "ModelDocument.h"

namespace eld::graphics {

class ModelDocumentBuilder {
public:
    ModelDocument build(const assets::model::Model& model) const;
};

}
