#pragma once

#include <cstdint>
#include <optional>
#include <vector>

namespace eld::assets::model {

using ModelId = std::uint16_t;

struct Vertex {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;

    std::optional<std::uint8_t> skin;

    bool operator==(const Vertex&) const = default;
};

// Runtime inspection metadata, never serialized.
struct FaceProvenance {
    ModelId modelId;
    std::uint32_t faceIndex;
    std::uint16_t originalColor;
    // Position in the selected NPC model list. Equal IDs may occur more than once.
    std::optional<std::uint16_t> npcSlot = std::nullopt;
    bool dialogueHead = false;
};

struct Face {
    std::uint32_t a = 0;
    std::uint32_t b = 0;
    std::uint32_t c = 0;

    std::uint16_t color = 0;

    std::uint8_t priority = 0;
    std::uint8_t alpha = 0;
    std::uint8_t renderType = 0;

    std::optional<std::uint8_t> skin;

    std::optional<std::uint16_t> textureId;
    std::optional<std::uint32_t> textureMappingIndex;

    std::optional<FaceProvenance> provenance;

    // Compare native content only.
    bool operator==(const Face& other) const {
        return a == other.a &&
               b == other.b &&
               c == other.c &&
               color == other.color &&
               priority == other.priority &&
               alpha == other.alpha &&
               renderType == other.renderType &&
               skin == other.skin &&
               textureId == other.textureId &&
               textureMappingIndex ==
                   other.textureMappingIndex;
    }
};

struct TextureMapping {
    std::uint32_t originVertex = 0;
    std::uint32_t uVertex = 0;
    std::uint32_t vVertex = 0;

    bool operator==(const TextureMapping&) const = default;
};

struct Model {
    std::vector<Vertex> vertices;
    std::vector<Face> faces;
    std::vector<TextureMapping> textureMappings;

    bool operator==(const Model&) const = default;
};

}
