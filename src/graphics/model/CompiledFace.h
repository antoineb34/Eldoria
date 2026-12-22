#pragma once

#include <algorithm>
#include <cstddef>
#include <optional>

#include "model/document/ModelDocument.h"

namespace eld::graphics {

struct CompiledFace {
    model::Id node, mesh, face;
    std::optional<model::Id> material;
};

// Resolve a native triangle in the exact document revision used to compile it.
// ModelCompiler visits nodes in order, emitting consecutive triangles for each
// polygon. Mirroring a node changes winding only. Instanced meshes repeat.
inline std::optional<CompiledFace> compiledFace(const ModelDocument& document, std::size_t nativeIndex) {
    for (const auto& node : document.nodes) {
        if (!node.mesh) continue;
        const auto mesh = std::ranges::find(document.meshes,*node.mesh,&model::Mesh::id);
        if (mesh == document.meshes.end()) return std::nullopt;
        for (const auto& face : mesh->faces) {
            const auto count = face.corners.size() == 3 ? 1 : triangulate(*mesh,face).size();
            if (nativeIndex < count)
                return CompiledFace{node.id,mesh->id,face.id,face.material};
            nativeIndex -= count;
        }
    }
    return std::nullopt;
}

}
