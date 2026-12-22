#pragma once

#include <unordered_set>

#include "model/ModelDraft.h"

namespace eld::forge {

graphics::model::Mesh& meshFor(ModelDraft& draft, const NamedGeometry& reference);
graphics::model::Material& materialFor(ModelDraft& draft, const NamedGeometry& reference);
// Used by selection previews as well as the revisioned select_geometry operation.
ModelSelection queryGeometry(const graphics::ModelDocument& document, const SelectGeometry& command);
const ModelSelection& selectionFor(const ModelDraft& draft, const std::string& name, bool requireFaces = false);
std::unordered_set<GeometryId> selectedVertices(const graphics::model::Mesh& mesh, const ModelSelection& selection);
std::vector<graphics::model::Face*> selectedFaces(graphics::model::Mesh& mesh, const ModelSelection& selection);
void reverseFace(graphics::model::Face& face);
void requireIndependentTopology(const graphics::ModelDocument& document, const graphics::model::Mesh& mesh);

void apply(ModelDraft& draft, const AddPrimitive& command);
void apply(ModelDraft& draft, const AddOrganic& command);
void apply(ModelDraft& draft, const SelectGeometry& command);
void apply(ModelDraft& draft, const TransformGeometry& command);
void apply(ModelDraft& draft, const SetNodeTransform& command);
void apply(ModelDraft& draft, const ExtrudeFaces& command);
void apply(ModelDraft& draft, const InsetFaces& command);
void apply(ModelDraft& draft, const SubdivideFaces& command);
void apply(ModelDraft& draft, const TriangulateFaces& command);
void apply(ModelDraft& draft, const DeleteFaces& command);
void apply(ModelDraft& draft, const FillFace& command);
void apply(ModelDraft& draft, const BridgeLoops& command);
void apply(ModelDraft& draft, const SplitEdges& command);
void apply(ModelDraft& draft, const DissolveEdge& command);
void apply(ModelDraft& draft, const WeldVertices& command);
void apply(ModelDraft& draft, const CollapseEdge& command);
void apply(ModelDraft& draft, const BevelFaces& command);
void apply(ModelDraft& draft, const LoopCut& command);
void apply(ModelDraft& draft, const BooleanModel& command);
void apply(ModelDraft& draft, const CreateModelMaterial& command);
void apply(ModelDraft& draft, const AssignModelMaterial& command);
void apply(ModelDraft& draft, const RecolorFaces& command);
void apply(ModelDraft& draft, const RetextureFaces& command);
void apply(ModelDraft& draft, const FlipFaceNormals& command);
void apply(ModelDraft& draft, const RecalculateFaceNormals& command);
void apply(ModelDraft& draft, const DuplicateModelMesh& command);
void apply(ModelDraft& draft, const MergeModelMeshes& command);
void apply(ModelDraft& draft, const SeparateModelFaces& command);
void apply(ModelDraft& draft, const ProjectFaceUvs& command);
void apply(ModelDraft& draft, const UnwrapFaceUvs& command);
void apply(ModelDraft& draft, const TransformFaceUvs& command);
void apply(ModelDraft& draft, const DeformGeometry& command);
void apply(ModelDraft& draft, const DecimateMesh& command);
void apply(ModelDraft& draft, const AnimationCommand& command);

}
