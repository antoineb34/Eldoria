#include "model/ModelWriter.h"

#include <algorithm>
#include <fstream>
#include <iomanip>
#include <limits>
#include <locale>
#include <sstream>
#include <unordered_map>
#include <unordered_set>

namespace eld::graphics {
namespace {
using namespace model;

bool identity(const Transform& transform) {
    const auto matrix = transform.matrix();
    for (std::size_t i = 0; i < 4; ++i) {
        for (std::size_t j = 0; j < 4; ++j) {
            if (matrix.m[i][j] != (i == j ? 1 : 0)) {
                return false;
            }
        }
    }
    return true;
}

std::vector<std::uint8_t> writeObj(const ModelDocument& document, const ModelWriteOptions& options) {
    document.validate();
    if (!options.geometryOnly && (!document.materials.empty() || !document.textures.empty() ||
        !document.skeletons.empty() || !document.skins.empty() || !document.animations.empty())) {
        throw std::invalid_argument("OBJ export requires geometry-only permission for materials, textures or animation");
    }
    for (const auto& node : document.nodes) {
        if (node.parent || !node.mesh || !identity(node.transform)) {
            throw std::invalid_argument("OBJ export requires flat, identity-transformed mesh nodes");
        }
    }
    std::unordered_set<Id> instanced;
    for (const auto& node : document.nodes) {
        if (!instanced.insert(*node.mesh).second) {
            throw std::invalid_argument("OBJ export cannot preserve mesh instances");
        }
    }
    if (instanced.size() != document.meshes.size()) {
        throw std::invalid_argument("OBJ export requires one node per mesh");
    }

    std::ostringstream output;
    output.imbue(std::locale::classic());
    output << std::setprecision(std::numeric_limits<float>::max_digits10);
    std::size_t positionNumber = 0, uvNumber = 0, normalNumber = 0;
    for (const auto& mesh : document.meshes) {
        if (mesh.name.find_first_of("\r\n#") != std::string::npos) {
            throw std::invalid_argument("OBJ mesh name contains a line or comment delimiter");
        }
        output << "o " << (mesh.name.empty() ? "mesh_" + std::to_string(mesh.id) : mesh.name) << '\n';
        std::unordered_map<Id, std::size_t> positions;
        std::unordered_set<Id> usedEdges;
        for (const auto& vertex : mesh.vertices) {
            if (vertex.nativeGroup && !options.geometryOnly) {
                throw std::invalid_argument("OBJ export requires permission to drop native vertex groups");
            }
            positions.emplace(vertex.id, ++positionNumber);
            output << "v " << vertex.position.x << ' ' << vertex.position.y << ' ' << vertex.position.z << '\n';
        }
        for (const auto& face : mesh.faces) {
            if (!options.geometryOnly && (face.nativeGroup || face.nativePriority || face.textureProjection ||
                face.shading == Shading::Unlit)) {
                throw std::invalid_argument("OBJ export requires permission to drop native face attributes");
            }
            for (const auto& corner : face.corners) {
                usedEdges.insert(corner.edge);
                if (corner.color && !options.geometryOnly) {
                    throw std::invalid_argument("OBJ export requires permission to drop corner colours");
                }
                if (corner.uv) {
                    output << "vt " << corner.uv->x << ' ' << corner.uv->y << '\n';
                }
                if (corner.normal) {
                    output << "vn " << corner.normal->x << ' ' << corner.normal->y << ' ' << corner.normal->z << '\n';
                }
            }
            output << (face.shading == Shading::Flat ? "s off\n" : "s 1\n") << 'f';
            for (const auto& corner : face.corners) {
                output << ' ' << positions.at(corner.vertex);
                if (corner.uv || corner.normal) {
                    output << '/';
                    if (corner.uv) {
                        output << ++uvNumber;
                    }
                    if (corner.normal) {
                        output << '/' << ++normalNumber;
                    }
                }
            }
            output << '\n';
        }
        if (!options.geometryOnly && (usedEdges.size() != mesh.edges.size() || !mesh.projections.empty() ||
            std::ranges::any_of(mesh.edges, [](const auto& edge) { return edge.sharp || edge.seam; }))) {
            throw std::invalid_argument("OBJ export requires permission to drop loose or annotated edges and projections");
        }
    }
    const auto result = output.str();
    return {result.begin(), result.end()};
}

}

std::vector<std::uint8_t> ModelWriter::write(const ModelDocument& document, ModelFormat format,
                                              const ModelWriteOptions& options) const {
    if (format != ModelFormat::Obj) {
        throw std::invalid_argument("Model export currently supports OBJ");
    }
    return writeObj(document, options);
}

void ModelWriter::write(const ModelDocument& document, const std::filesystem::path& path, ModelFormat format,
                        const ModelWriteOptions& options) const {
    const auto bytes = write(document, format, options);
    std::ofstream output(path, std::ios::binary);
    output.write(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    output.close();
    if (!output) {
        throw std::runtime_error("Could not write external model " + path.string());
    }
}

}
