#pragma once

#include "assets/model/Model.h"
#include "model/document/ModelDocument.h"

namespace eld::graphics {

class ModelDocumentBuilder {
public:
    ModelDocument build(const assets::model::Model& source) const;
};

}
