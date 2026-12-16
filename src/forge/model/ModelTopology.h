#pragma once

#include "model/ModelCommand.h"

namespace eld::forge {

ModelSelection collapseEdges(graphics::ModelDocument& document, const ModelSelection& selected);
ModelSelection weldVertices(graphics::ModelDocument& document, const ModelSelection& selected, float distance);
ModelSelection dissolveEdges(graphics::ModelDocument& document, const ModelSelection& selected);
ModelSelection splitFaces(graphics::ModelDocument& document, const ModelSelection& selected);
ModelSelection decimatePlanarFans(graphics::ModelDocument& document, const ModelSelection& selected);
ModelSelection bridgeBoundaries(graphics::ModelDocument& document, const ModelSelection& first,
                               const ModelSelection& second, std::uint16_t offset);
ModelSelection cutQuadStrip(graphics::ModelDocument& document, const ModelSelection& selected);
ModelSelection insetFaces(graphics::ModelDocument& document, const ModelSelection& selected, float width);
ModelSelection subdivideEdges(graphics::ModelDocument& document, const ModelSelection& selected);
ModelSelection bevelVertices(graphics::ModelDocument& document, const ModelSelection& selected, float width);
ModelSelection fillBoundary(graphics::ModelDocument& document, const ModelSelection& selected);

}
