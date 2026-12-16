#include "appearance/ModelAssembly.h"

namespace eld::graphics {

void appendModelPart(assets::model::Model& destination, const assets::model::Model& part) {
    const auto vertexOffset = static_cast<std::uint32_t>(destination.vertices.size());
    const auto mappingOffset = static_cast<std::uint32_t>(destination.textureMappings.size());

    destination.vertices.insert(destination.vertices.end(), part.vertices.begin(), part.vertices.end());
    for (auto face : part.faces) {
        face.a += vertexOffset;
        face.b += vertexOffset;
        face.c += vertexOffset;
        if (face.textureMappingIndex) {
            *face.textureMappingIndex += mappingOffset;
        }
        destination.faces.push_back(face);
    }
    for (auto mapping : part.textureMappings) {
        mapping.originVertex += vertexOffset;
        mapping.uVertex += vertexOffset;
        mapping.vVertex += vertexOffset;
        destination.textureMappings.push_back(mapping);
    }
}

}
