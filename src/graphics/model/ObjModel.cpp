#include "ModelReader.h"
#include "ModelWriter.h"

#include <charconv>
#include <fstream>
#include <iomanip>
#include <limits>
#include <locale>
#include <sstream>
#include <stdexcept>
#include <string_view>

namespace eld::graphics {
namespace detail { ModelDocument readObj(std::span<const std::uint8_t> bytes); }
namespace {

using namespace model_document;

std::string_view token(std::string_view& line) {
    const auto start = line.find_first_not_of(" \t\r");
    if (start == line.npos) {
        line = {};
        return {};
    }
    line.remove_prefix(start);
    const auto end = line.find_first_of(" \t\r");
    const auto value = line.substr(0, end);
    line.remove_prefix(value.size());
    return value;
}

template<class Number>
Number numeric(std::string_view value) {
    Number result{};
    if (value.empty()) {
        throw std::invalid_argument("missing numeric field");
    }
    const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), result);
    if (error != std::errc{} || end != value.data() + value.size()) {
        throw std::invalid_argument("invalid numeric field");
    }
    return result;
}

template<class Value>
const Value& objIndex(std::string_view value, const std::vector<Value>& entries) {
    const auto source = numeric<std::int64_t>(value);
    const auto offset = source < 0 ? static_cast<std::int64_t>(entries.size()) + source : source - 1;
    if (!source || offset < 0 || static_cast<std::uint64_t>(offset) >= entries.size()) {
        throw std::invalid_argument("face references a vertex, UV or normal outside its table");
    }
    return entries[static_cast<std::size_t>(offset)];
}

bool identity(const math::Mat4& matrix) {
    for (unsigned column = 0; column < 4; ++column) {
        for (unsigned row = 0; row < 4; ++row) {
            if (matrix.m[column][row] != (column == row ? 1.0f : 0.0f)) {
                return false;
            }
        }
    }
    return true;
}

}

ModelDocument detail::readObj(std::span<const std::uint8_t> bytes) {
    if (bytes.size() > 256 * 1024 * 1024) {
        throw std::invalid_argument("OBJ exceeds the model input limit");
    }
    ModelDocument document;
    const auto meshId = document.allocateId();
    auto& mesh = document.meshes[meshId];
    document.nodes.emplace(document.allocateId(), Node{.mesh = meshId});
    std::vector<ModelElementId> vertices;
    std::vector<math::Vec2> uv;
    std::vector<math::Vec3> normals;
    Shading shading = Shading::Flat;
    std::size_t lineNumber = 0;
    std::string_view text(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    try {
        while (!text.empty()) {
            ++lineNumber;
            auto line = text.substr(0, text.find('\n'));
            text.remove_prefix(std::min(line.size() + 1, text.size()));
            line = line.substr(0, line.find('#'));
            const auto command = token(line);
            if (command.empty()) {
                continue;
            }
            if (command == "v" || command == "vn") {
                const math::Vec3 position{numeric<float>(token(line)), numeric<float>(token(line)), numeric<float>(token(line))};
                if (command == "v") {
                    const auto id = document.allocateId();
                    vertices.push_back(id);
                    mesh.vertices.emplace(id, Vertex{position, {}});
                } else {
                    normals.push_back(position);
                }
            } else if (command == "vt") {
                uv.push_back({numeric<float>(token(line)), 1.0f - numeric<float>(token(line))});
            } else if (command == "s") {
                const auto mode = token(line);
                if (mode != "off" && mode != "0" && mode != "1" && mode != "on") {
                    throw std::invalid_argument("only one OBJ smoothing group is supported");
                }
                shading = mode == "off" || mode == "0" ? Shading::Flat : Shading::Smooth;
            } else if (command == "o") {
                if (!mesh.name.empty()) {
                    throw std::invalid_argument("only one OBJ object is supported");
                }
                const auto start = line.find_first_not_of(" \t\r");
                if (start != line.npos) {
                    mesh.name = std::string(line.substr(start, line.find_last_not_of(" \t\r") - start + 1));
                }
                line = {};
            } else if (command == "f") {
                std::vector<ModelElementId> loop;
                std::vector<std::optional<math::Vec2>> faceUv;
                std::vector<std::optional<math::Vec3>> faceNormals;
                for (auto item = token(line); !item.empty(); item = token(line)) {
                    const auto slash = item.find('/');
                    loop.push_back(objIndex(item.substr(0, slash), vertices));
                    std::optional<math::Vec2> texture;
                    std::optional<math::Vec3> normal;
                    if (slash != item.npos) {
                        item.remove_prefix(slash + 1);
                        const auto second = item.find('/');
                        const auto index = item.substr(0, second);
                        if (!index.empty()) {
                            texture = objIndex(index, uv);
                        }
                        if (second != item.npos) {
                            normal = objIndex(item.substr(second + 1), normals);
                        }
                    }
                    faceUv.push_back(texture);
                    faceNormals.push_back(normal);
                }
                auto& face = mesh.faces.at(document.addFace(mesh, loop));
                face.shading = shading;
                for (std::size_t i = 0; i < face.corners.size(); ++i) {
                    face.corners[i].uv = faceUv[i];
                    face.corners[i].normal = faceNormals[i];
                }
            } else {
                throw std::invalid_argument("unsupported OBJ statement " + std::string(command));
            }
            if (!token(line).empty()) {
                throw std::invalid_argument("unsupported extra fields");
            }
        }
        document.rebuildEdges(mesh);
        document.validate();
        return document;
    } catch (const std::invalid_argument& error) {
        throw std::invalid_argument("OBJ line " + std::to_string(lineNumber) + ": " + error.what());
    }
}

std::string ModelWriter::writeObj(const ModelDocument& document) const {
    document.validate();
    if (document.meshes.size() != 1 || document.nodes.size() > 1 ||
        !document.materials.empty() || !document.textures.empty() || !document.skins.empty() ||
        !document.skeletons.empty() || !document.animations.empty()) {
        throw std::invalid_argument("OBJ export requires one mesh with no materials, rigs or animation");
    }
    const auto& [meshId, mesh] = *document.meshes.begin();
    if (!document.nodes.empty()) {
        const auto& node = document.nodes.begin()->second;
        if (!identity(node.local) || node.mesh != meshId || !node.name.empty()) {
            throw std::invalid_argument("OBJ export cannot preserve the selected node attributes");
        }
    }
    if (!mesh.projections.empty()) {
        throw std::invalid_argument("OBJ export cannot preserve geometric texture projections");
    }

    std::ostringstream output;
    output.imbue(std::locale::classic());
    output << std::setprecision(std::numeric_limits<float>::max_digits10);
    if (!mesh.name.empty()) {
        if (mesh.name.find_first_of("\r\n#") != mesh.name.npos) {
            throw std::invalid_argument("OBJ object name contains a reserved character");
        }
        output << "o " << mesh.name << '\n';
    }
    std::map<ModelElementId, std::size_t> vertices;
    for (const auto& [id, vertex] : mesh.vertices) {
        if (vertex.deformationGroup) {
            throw std::invalid_argument("OBJ export cannot preserve vertex deformation groups");
        }
        vertices.emplace(id, vertices.size() + 1);
        const auto position = vertex.position;
        output << "v " << position.x << ' ' << position.y << ' ' << position.z << '\n';
    }
    for (const auto& [id, edge] : mesh.edges) {
        if (edge.seam || edge.sharp) {
            throw std::invalid_argument("OBJ export cannot preserve explicit edge flags");
        }
    }
    std::size_t uv = 0, normals = 0;
    for (const auto& [id, face] : mesh.faces) {
        if (face.sortPriority || face.deformationGroup || face.preserveCollapsedTriangle) {
            throw std::invalid_argument("OBJ export cannot preserve face priority, grouping or collapse policy");
        }
        output << (face.shading == Shading::Flat ? "s off\n" : "s 1\n");
        std::ostringstream loop;
        loop.imbue(std::locale::classic());
        loop << 'f';
        for (const auto& corner : face.corners) {
            if (corner.color) {
                throw std::invalid_argument("OBJ export cannot preserve corner colors");
            }
            loop << ' ' << vertices.at(corner.vertex);
            if (corner.uv || corner.normal) {
                loop << '/';
                if (corner.uv) {
                    output << "vt " << corner.uv->x << ' ' << 1.0f - corner.uv->y << '\n';
                    loop << ++uv;
                }
                if (corner.normal) {
                    output << "vn " << corner.normal->x << ' ' << corner.normal->y << ' ' << corner.normal->z << '\n';
                    loop << '/' << ++normals;
                }
            }
        }
        output << loop.str() << '\n';
    }
    return std::move(output).str();
}

void ModelWriter::write(const std::filesystem::path& path, const ModelDocument& document) const {
    if (path.extension() != ".obj") {
        throw std::invalid_argument("Unsupported model export extension: " + path.extension().string());
    }
    const auto content = writeObj(document);
    std::ofstream output(path, std::ios::binary);
    if (!output.write(content.data(), static_cast<std::streamsize>(content.size()))) {
        throw std::runtime_error("Could not write model file at " + path.string());
    }
}

}
