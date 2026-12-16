#include "model/ModelReader.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <fstream>
#include <limits>
#include <unordered_map>

namespace eld::graphics {

ModelDocument readGlbModel(std::span<const std::uint8_t> bytes);

namespace {

using namespace model;

[[noreturn]] void malformed(std::size_t line, const char* detail) {
    throw ModelReadError(ModelReadErrorKind::Structure, "OBJ line " + std::to_string(line) + ": " + detail);
}

template<class T>
T number(std::string_view value, std::size_t line) {
    T result{};
    if (value.starts_with('+')) {
        value.remove_prefix(1);
    }
    const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), result);
    if (error != std::errc{} || end != value.data() + value.size()) {
        malformed(line, "invalid numeric field");
    }
    return result;
}

std::vector<std::string_view> words(std::string_view line) {
    std::vector<std::string_view> fields;
    constexpr std::string_view whitespace = " \t\r";
    for (auto begin = line.find_first_not_of(whitespace); begin != std::string_view::npos;) {
        const auto end = line.find_first_of(whitespace, begin);
        fields.push_back(line.substr(begin, end == std::string_view::npos ? end : end - begin));
        begin = end == std::string_view::npos ? end : line.find_first_not_of(whitespace, end);
    }
    return fields;
}

std::size_t vertexIndex(std::string_view value, std::size_t count, std::size_t line) {
    const auto index = number<std::int64_t>(value, line);
    if (!index || (index > 0 && std::uint64_t(index) > count) ||
        (index < 0 && std::uint64_t(-(index + 1)) >= count)) {
        malformed(line, "face index is outside its declared attribute table");
    }
    return index > 0 ? static_cast<std::size_t>(index - 1) : count - static_cast<std::size_t>(-(index + 1)) - 1;
}

class ObjImport {
public:
    ModelDocument read(std::string_view text) {
        std::size_t lineNumber = 0;
        while (!text.empty()) {
            const auto end = text.find('\n');
            const auto line = text.substr(0, end);
            parse(line.substr(0, line.find('#')), ++lineNumber);
            text = end == std::string_view::npos ? std::string_view{} : text.substr(end + 1);
        }
        finishMesh();
        document_.validate();
        return std::move(document_);
    }

private:
    void finishMesh() {
        if (mesh_.vertices.empty() && mesh_.faces.empty()) {
            return;
        }
        mesh_.id = document_.allocateId();
        connectFaces(document_, mesh_);
        document_.nodes.push_back({.id = document_.allocateId(), .name = mesh_.name, .mesh = mesh_.id});
        document_.meshes.push_back(std::move(mesh_));
        mesh_ = {};
        local_.clear();
    }

    Id vertex(std::size_t index) {
        auto [found, inserted] = local_.try_emplace(index, 0);
        if (inserted) {
            found->second = document_.allocateId();
            mesh_.vertices.push_back({found->second, positions_.at(index)});
        }
        return found->second;
    }

    Corner corner(std::string_view value, std::size_t line) {
        const auto slash = value.find('/');
        Corner result{.id = document_.allocateId(),
            .vertex = vertex(vertexIndex(value.substr(0, slash), positions_.size(), line)), .edge = 0};
        if (slash != std::string_view::npos) {
            const auto remainder = value.substr(slash + 1);
            const auto separator = remainder.find('/');
            const auto uv = remainder.substr(0, separator);
            if (!uv.empty()) {
                result.uv = uvs_.at(vertexIndex(uv, uvs_.size(), line));
            }
            if (separator != std::string_view::npos) {
                result.normal = normals_.at(vertexIndex(remainder.substr(separator + 1), normals_.size(), line));
            } else if (uv.empty()) {
                malformed(line, "incomplete face attribute index");
            }
        }
        return result;
    }

    void parse(std::string_view line, std::size_t ordinal) {
        const auto parts = words(line);
        if (parts.empty()) {
            return;
        }
        const auto label = parts[0];
        if (label == "v" || label == "vn") {
            if (parts.size() != 4) {
                malformed(ordinal, "expected three components");
            }
            const math::Vec3 value{number<float>(parts[1], ordinal), number<float>(parts[2], ordinal),
                                   number<float>(parts[3], ordinal)};
            if (label == "v") {
                positions_.push_back(value);
                vertex(positions_.size() - 1);
            } else {
                normals_.push_back(value);
            }
        } else if (label == "vt") {
            if (parts.size() != 3) {
                malformed(ordinal, "expected two texture coordinates");
            }
            uvs_.push_back({number<float>(parts[1], ordinal), number<float>(parts[2], ordinal)});
        } else if (label == "o") {
            if (parts.size() < 2) {
                malformed(ordinal, "object requires a name");
            }
            if (!mesh_.name.empty() || !mesh_.faces.empty()) {
                finishMesh();
            }
            const auto last = parts.back().data() + parts.back().size();
            mesh_.name = std::string(parts[1].data(), last);
        } else if (label == "s") {
            if (parts.size() != 2 || (parts[1] != "off" && parts[1] != "0" &&
                                      parts[1] != "on" && parts[1] != "1")) {
                malformed(ordinal, "only off and one smoothing group are supported");
            }
            shading_ = parts[1] == "off" || parts[1] == "0" ? Shading::Flat : Shading::Smooth;
        } else if (label == "f") {
            if (parts.size() < 4) {
                malformed(ordinal, "face requires at least three corners");
            }
            Face face{.id = document_.allocateId(), .shading = shading_};
            for (std::size_t index = 1; index < parts.size(); ++index) {
                face.corners.push_back(corner(parts[index], ordinal));
            }
            mesh_.faces.push_back(std::move(face));
        } else {
            throw ModelReadError(ModelReadErrorKind::Unsupported,
                "Unsupported OBJ directive " + std::string(label) + " at line " + std::to_string(ordinal));
        }
    }

    ModelDocument document_;
    std::vector<math::Vec3> positions_;
    std::vector<math::Vec3> normals_;
    std::vector<math::Vec2> uvs_;
    std::unordered_map<std::size_t, Id> local_;
    Mesh mesh_{};
    Shading shading_ = Shading::Flat;
};

}

ModelDocument ModelReader::read(std::span<const std::uint8_t> bytes, ModelFormat format) const {
    switch (format) {
    case ModelFormat::Glb: return readGlbModel(bytes);
    case ModelFormat::Obj:
        return ObjImport{}.read(bytes.empty() ? std::string_view{} :
            std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
    }
    throw ModelReadError(ModelReadErrorKind::Unsupported, "Unknown model format");
}

ModelDocument ModelReader::read(const std::filesystem::path& path) const {
    std::string extension = path.extension().string();
    std::ranges::transform(extension, extension.begin(), [](unsigned char value) {
        return static_cast<char>(std::tolower(value));
    });
    ModelFormat format;
    if (extension == ".glb") {
        format = ModelFormat::Glb;
    } else if (extension == ".obj") {
        format = ModelFormat::Obj;
    } else {
        throw ModelReadError(ModelReadErrorKind::Unsupported, "Model path requires a .glb or .obj extension");
    }
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    const auto size = input.tellg();
    if (size < 0 || size > std::numeric_limits<int>::max()) {
        throw ModelReadError(ModelReadErrorKind::Io, "Could not open supported model size at " + path.string());
    }
    input.seekg(0);
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
    if (!input.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()))) {
        throw ModelReadError(ModelReadErrorKind::Io, "Could not read model bytes at " + path.string());
    }
    return read(bytes, format);
}

}
