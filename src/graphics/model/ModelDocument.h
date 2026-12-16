#pragma once

#include <array>
#include <unordered_map>
#include <vector>

#include "model/animation/AnimationClip.h"
#include "model/material/Material.h"
#include "model/node/Node.h"
#include "model/skeleton/Skeleton.h"

namespace eld::graphics {

class ModelDocument {
public:
    std::vector<model::Node> nodes;
    std::vector<model::Mesh> meshes;
    std::vector<model::Material> materials;
    std::vector<model::Texture> textures;
    std::vector<model::Skeleton> skeletons;
    std::vector<model::Skin> skins;
    std::vector<model::AnimationClip> animations;

    model::Id allocateId();
    void validate() const;

private:
    model::Id nextId_ = 1;
};

// Resolve next-corner edges for new or edited faces, retaining valid edge IDs.
void connectFaces(ModelDocument& document, model::Mesh& mesh);

// Evaluate all nodes after validation. Child transforms compose with the parent.
std::unordered_map<model::Id, math::Mat4> worldTransforms(const ModelDocument& document);
std::unordered_map<model::Id, math::Mat4> worldTransforms(
    const ModelDocument& document, const std::unordered_map<model::Id, model::Transform>& localOverrides);

// Return ordered triples of corner positions in the face loop.
std::vector<std::array<std::size_t, 3>> triangulate(const model::Mesh& mesh, const model::Face& face);

}
