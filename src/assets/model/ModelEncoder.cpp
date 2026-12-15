#include "model/ModelEncoder.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>

#include "binary/ByteWriter.h"

namespace eld::model {
namespace {

using eld::binary::ByteWriter;

constexpr auto MaxU8 = std::numeric_limits<std::uint8_t>::max();
constexpr auto MaxU16 = std::numeric_limits<std::uint16_t>::max();
constexpr int MinSmart = -16384;
constexpr int MaxSmart = 16383;
constexpr std::uint8_t PerFacePriority = 255;
constexpr std::size_t FooterSize = 18;

std::invalid_argument invalidModel(const ModelData& data, const std::string& reason) {
    return std::invalid_argument("Cannot encode model " + std::to_string(data.id) + ": " + reason);
}

template<class Element>
bool hasSkins(const ModelData& data, const std::vector<Element>& elements, std::string_view section) {
    if (elements.empty()) {
        return false;
    }

    const bool present = elements.front().skin.has_value();
    if (std::ranges::any_of(elements, [present](const Element& element) {
        return element.skin.has_value() != present;
    })) {
        throw invalidModel(data, std::string(section) + " skins must be present for every element or absent");
    }
    return present;
}

struct CoordinateStep {
    int firstPosition;
    std::size_t predecessorOffset;
};

int coordinateDeltaSize(int delta) {
    if (delta == 0) {
        return 0;
    }
    return delta >= -64 && delta <= 63 ? 1 : 2;
}

ByteWriter encodeAxis(
    const ModelData& data, float Vertex::* coordinate, char axis,
    std::uint8_t flag, std::vector<std::uint8_t>& vertexFlags
) {
    // With at most 65535 stream bytes and 16384 units per two-byte delta,
    // every reachable integer and its decoded float have magnitude below 2^29.
    constexpr float CoordinateBound = 536870912.0f;
    constexpr int Unreachable = MaxU16 + 1;
    std::vector<CoordinateStep> steps;
    std::vector<int> predecessors;
    steps.reserve(data.vertices.size());
    predecessors.reserve(data.vertices.size());
    std::vector<int> previousSizes{0};
    std::vector<int> sizes;
    int previousFirst = 0;

    // At large coordinates multiple native integers decode to the same float.
    // Keep the shortest path to each possible integer so rounding cannot make
    // a later delta or the stream length invalid. Break ties by lower position.
    for (std::size_t i = 0; i < data.vertices.size(); ++i) {
        const float value = data.vertices[i].*coordinate;
        if (!std::isfinite(value) || std::abs(value) > CoordinateBound || std::trunc(value) != value) {
            throw invalidModel(data, "invalid " + std::string(1, axis) +
                " coordinate at vertex " + std::to_string(i));
        }
        int first = static_cast<int>(value);
        int last = first;
        while (static_cast<float>(first - 1) == value) {
            --first;
        }
        while (static_cast<float>(last + 1) == value) {
            ++last;
        }

        steps.push_back({first, predecessors.size()});
        sizes.clear();
        for (int position = first; position <= last; ++position) {
            int bestSize = Unreachable;
            int bestPrevious = 0;
            for (std::size_t j = 0; j < previousSizes.size(); ++j) {
                const int previous = previousFirst + static_cast<int>(j);
                const int delta = position - previous;
                if (delta < MinSmart || delta > MaxSmart) {
                    continue;
                }
                const int size = previousSizes[j] + coordinateDeltaSize(delta);
                if (size < bestSize) {
                    bestSize = size;
                    bestPrevious = previous;
                }
            }
            sizes.push_back(bestSize);
            predecessors.push_back(bestPrevious);
        }
        if (std::ranges::all_of(sizes, [=](int size) { return size == Unreachable; })) {
            throw invalidModel(data, std::string(1, axis) +
                " coordinate delta or stream length exceeds native limits at vertex " + std::to_string(i));
        }
        previousSizes.swap(sizes);
        previousFirst = first;
    }

    const auto shortest = std::ranges::min_element(previousSizes);
    int position = previousFirst + static_cast<int>(shortest - previousSizes.begin());
    std::vector<int> deltas(steps.size());
    for (std::size_t i = steps.size(); i > 0; --i) {
        const auto& step = steps[i - 1];
        const auto candidate = static_cast<std::size_t>(position - step.firstPosition);
        const int previous = predecessors[step.predecessorOffset + candidate];
        deltas[i - 1] = position - previous;
        position = previous;
    }

    ByteWriter stream(static_cast<std::size_t>(*shortest));
    for (std::size_t i = 0; i < deltas.size(); ++i) {
        if (deltas[i] != 0) {
            vertexFlags[i] |= flag;
            stream.writeSignedSmart(deltas[i]);
        }
    }
    return stream;
}

std::uint8_t faceInfo(const ModelData& data, const Face& face, std::size_t index) {
    const auto invalidFace = [&](const char* reason) {
        return invalidModel(data, "face " + std::to_string(index) + " " + reason);
    };
    if (face.renderType > 1) {
        throw invalidFace("render type exceeds one bit");
    }
    if (face.textureId.has_value() != face.textureMappingIndex.has_value()) {
        throw invalidFace("requires both a texture ID and a texture mapping index");
    }
    if (!face.textureId) {
        return face.renderType;
    }
    if (*face.textureId != face.color) {
        throw invalidFace("texture ID must equal its native colour word");
    }
    const auto mapping = *face.textureMappingIndex;
    if (mapping > 63 || mapping >= data.textureMappings.size()) {
        throw invalidFace("texture mapping index exceeds the six-bit field or the mapping table");
    }
    return static_cast<std::uint8_t>((mapping << 2) | 2 | face.renderType);
}

}

std::vector<std::uint8_t> ModelEncoder::encode(const ModelData& data) const {
    const auto vertexCount = data.vertices.size();
    const auto faceCount = data.faces.size();
    const auto mappingCount = data.textureMappings.size();
    if (vertexCount > MaxU16 || faceCount > MaxU16 || mappingCount > MaxU8) {
        throw invalidModel(data, "vertex, face or texture mapping count exceeds its footer field");
    }

    const bool vertexSkinsPresent = hasSkins(data, data.vertices, "vertex");
    const bool faceSkinsPresent = hasSkins(data, data.faces, "face");
    const bool alphasPresent = std::ranges::any_of(data.faces, [](const Face& face) {
        return face.alpha != 0;
    });
    const std::uint8_t globalPriority = data.faces.empty() ? 0 : data.faces.front().priority;
    const bool prioritiesPresent = globalPriority == PerFacePriority ||
        std::ranges::any_of(data.faces, [globalPriority](const Face& face) {
            return face.priority != globalPriority;
        });

    std::vector<std::uint8_t> vertexFlags(vertexCount);
    const auto xData = encodeAxis(data, &Vertex::x, 'x', 1, vertexFlags);
    const auto yData = encodeAxis(data, &Vertex::y, 'y', 2, vertexFlags);
    const auto zData = encodeAxis(data, &Vertex::z, 'z', 4, vertexFlags);
    ByteWriter vertexSkins(vertexSkinsPresent ? vertexCount : 0);
    if (vertexSkinsPresent) {
        for (const auto& vertex : data.vertices) {
            vertexSkins.writeU8(*vertex.skin);
        }
    }

    ByteWriter faceTypes(faceCount);
    ByteWriter faceTextures(faceCount);
    ByteWriter faceAlphas(alphasPresent ? faceCount : 0);
    ByteWriter faceSkins(faceSkinsPresent ? faceCount : 0);
    ByteWriter facePriorities(prioritiesPresent ? faceCount : 0);
    ByteWriter faceData;
    ByteWriter faceColors(faceCount * 2);
    bool faceInfoPresent = false;

    const Face initialFace;
    const Face* previousFace = &initialFace;
    for (std::size_t i = 0; i < faceCount; ++i) {
        const auto& face = data.faces[i];
        if (face.a >= vertexCount || face.b >= vertexCount || face.c >= vertexCount) {
            throw invalidModel(data, "face " + std::to_string(i) + " vertex index is outside the vertex table");
        }

        const auto writeIndex = [&](std::uint32_t index, std::uint32_t previous) {
            const int delta = static_cast<int>(index) - static_cast<int>(previous);
            if (delta < MinSmart || delta > MaxSmart) {
                throw invalidModel(data, "face " + std::to_string(i) + " index delta exceeds signed smart range");
            }
            faceData.writeSignedSmart(delta);
        };

        // Reuse requires the final index to fit one delta from the previous face.
        // Opcode 1 can reach it through face.a and face.b instead.
        const int reuseDelta = static_cast<int>(face.c) - static_cast<int>(previousFace->c);
        const bool canReuse = reuseDelta >= MinSmart && reuseDelta <= MaxSmart;
        auto indexBase = previousFace->c;
        if (canReuse && face.a == previousFace->a && face.b == previousFace->c) {
            faceTypes.writeU8(2);
        } else if (canReuse && face.a == previousFace->c && face.b == previousFace->b) {
            faceTypes.writeU8(3);
        } else if (canReuse && face.a == previousFace->b && face.b == previousFace->a) {
            faceTypes.writeU8(4);
        } else {
            faceTypes.writeU8(1);
            writeIndex(face.a, previousFace->c);
            writeIndex(face.b, face.a);
            indexBase = face.b;
        }
        writeIndex(face.c, indexBase);
        previousFace = &face;
        if (faceData.size() > MaxU16) {
            throw invalidModel(data, "face index stream length exceeds its footer field");
        }

        const auto info = faceInfo(data, face, i);
        faceInfoPresent |= info != 0;
        faceTextures.writeU8(info);
        faceColors.writeU16(face.color);
        if (prioritiesPresent) {
            facePriorities.writeU8(face.priority);
        }
        if (faceSkinsPresent) {
            faceSkins.writeU8(*face.skin);
        }
        if (alphasPresent) {
            faceAlphas.writeU8(face.alpha);
        }
    }

    ByteWriter textureTriangles(mappingCount * 6);
    for (std::size_t i = 0; i < mappingCount; ++i) {
        const auto& mapping = data.textureMappings[i];
        for (const auto vertex : {mapping.originVertex, mapping.uVertex, mapping.vVertex}) {
            if (vertex >= vertexCount) {
                throw invalidModel(data, "texture mapping " + std::to_string(i) +
                    " vertex index is outside the vertex table");
            }
            textureTriangles.writeU16(static_cast<std::uint16_t>(vertex));
        }
    }

    // The decoder derives each offset from the checked counts and stream sizes.
    const std::array<std::span<const std::uint8_t>, 13> sections{
        vertexFlags, faceTypes.data(), facePriorities.data(), faceSkins.data(),
        faceInfoPresent ? std::span<const std::uint8_t>(faceTextures.data()) : std::span<const std::uint8_t>{},
        vertexSkins.data(), faceAlphas.data(), faceData.data(), faceColors.data(),
        textureTriangles.data(), xData.data(), yData.data(), zData.data()
    };
    std::size_t payloadSize = FooterSize;
    for (const auto section : sections) {
        payloadSize += section.size();
    }
    ByteWriter payload(payloadSize);
    for (const auto section : sections) {
        payload.writeBytes(section);
    }
    payload.writeU16(static_cast<std::uint16_t>(vertexCount));
    payload.writeU16(static_cast<std::uint16_t>(faceCount));
    payload.writeU8(static_cast<std::uint8_t>(mappingCount));
    payload.writeU8(faceInfoPresent);
    payload.writeU8(prioritiesPresent ? PerFacePriority : globalPriority);
    payload.writeU8(alphasPresent);
    payload.writeU8(faceSkinsPresent);
    payload.writeU8(vertexSkinsPresent);
    payload.writeU16(static_cast<std::uint16_t>(xData.size()));
    payload.writeU16(static_cast<std::uint16_t>(yData.size()));
    payload.writeU16(static_cast<std::uint16_t>(zData.size()));
    payload.writeU16(static_cast<std::uint16_t>(faceData.size()));
    return payload.takeData();
}

}
