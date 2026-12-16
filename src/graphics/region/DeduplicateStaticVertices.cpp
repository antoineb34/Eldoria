#include "region/DeduplicateStaticVertices.h"

#include <array>
#include <bit>
#include <cstdint>
#include <limits>
#include <unordered_map>
#include <vector>

namespace eld::graphics {
namespace {

// Keep distinct bit patterns for every uploaded position, normal, UV and colour component.
using VertexBits = std::array<std::uint32_t, 12>;

struct VertexHash {
    std::size_t operator()(const VertexBits& vertex) const noexcept {
        std::uint64_t hash = 14695981039346656037ull;
        for (const auto bits : vertex) {
            hash = (hash ^ bits) * 1099511628211ull;
        }
        return static_cast<std::size_t>(hash);
    }
};

}

void deduplicateStaticVertices(eld::render::RenderMesh& mesh) {
    auto& vertices = mesh.vertices;
    if (vertices.empty() || vertices.size() > std::numeric_limits<std::uint32_t>::max()) {
        return;
    }

    std::vector<std::uint32_t> remap(vertices.size());
    std::uint32_t next = 0;
    {
        std::unordered_map<VertexBits, std::uint32_t, VertexHash> unique;
        unique.reserve(vertices.size());
        for (std::size_t i = 0; i < vertices.size(); ++i) {
            const auto bits = std::bit_cast<VertexBits>(vertices[i]);
            const auto [entry, inserted] = unique.try_emplace(bits, next);
            remap[i] = entry->second;
            if (inserted) {
                vertices[next] = vertices[i];
                ++next;
            }
        }
    }

    for (auto& index : mesh.indices) {
        index = remap.at(index);
    }
    vertices.resize(next);
    vertices.shrink_to_fit();
}

}
