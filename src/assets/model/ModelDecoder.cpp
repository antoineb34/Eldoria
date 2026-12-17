#include "model/ModelDecoder.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <utility>

#include "binary/ByteReader.h"

namespace eld::assets::model {

Model ModelDecoder::decode(
    std::span<const std::uint8_t> payload, eld::binary::BinaryLayout* layout
) const try {
    constexpr std::size_t FooterSize = 18;

    if (payload.size() < FooterSize) {
        throw ModelDecodeError(ModelDecodeErrorKind::Header, "Native model footer is truncated");
    }

    std::span<const std::uint8_t> body =
        payload.first(payload.size() - FooterSize);

    eld::binary::ByteReader footer(
        payload.last(FooterSize)
    );

    const auto vertexCount = footer.readU16();
    const auto faceCount = footer.readU16();
    const auto textureMappingCount = footer.readU8();

    const auto texture = footer.readU8();
    const auto priority = footer.readU8();
    const auto alpha = footer.readU8();
    const auto faceSkin = footer.readU8();
    const auto vertexSkin = footer.readU8();

    if (texture > 1 || alpha > 1 || faceSkin > 1 || vertexSkin > 1) {
        throw ModelDecodeError(ModelDecodeErrorKind::Header, "Invalid native model section flag");
    }

    const auto xLength = footer.readU16();
    const auto yLength = footer.readU16();
    const auto zLength = footer.readU16();
    const auto faceDataLength = footer.readU16();


    // Body streams

    std::size_t offset = 0;


    if (layout) {
        layout->clear();

    }

    auto section = [&](std::string_view name,
                       std::size_t size) {

        if (
            offset > body.size() ||
            size > body.size() - offset
        ) {
            throw ModelDecodeError(ModelDecodeErrorKind::Layout, "Native model section exceeds the body");
        }

        eld::binary::ByteReader reader(
            body.subspan(offset, size)
        );


        if (layout)
            layout->add(name, offset, size);

        offset += size;
        return reader;
    };

    auto vertexFlags = section("vertex flags", vertexCount);
    auto faceTypes = section("face types", faceCount);

    auto facePriorities = section("face priorities", priority == 255 ? faceCount : 0);

    auto faceSkins = section("face skins", faceSkin == 1 ? faceCount : 0);

    auto faceTextures = section("face textures", texture == 1 ? faceCount : 0);

    auto vertexSkins = section("vertex skins", vertexSkin == 1 ? vertexCount : 0);

    auto faceAlphas = section("face alphas", alpha == 1 ? faceCount : 0);

    auto faceData = section("face data", faceDataLength);
    auto faceColors = section("face colors", faceCount * 2);
    auto textureTriangles = section("texture triangles", textureMappingCount * 6);

    auto xData = section("x data", xLength);
    auto yData = section("y data", yLength);
    auto zData = section("z data", zLength);

    if (offset != body.size()) {
        throw ModelDecodeError(ModelDecodeErrorKind::Layout, "Native model body contains unclaimed bytes");
    }


    // Model

    Model model;

    model.vertices.resize(vertexCount);
    model.faces.resize(faceCount);
    model.textureMappings.resize(textureMappingCount);


    // Vertices

    int x = 0;
    int y = 0;
    int z = 0;

    for (Vertex& vertex : model.vertices) {
        const auto flags = vertexFlags.readU8();
        if (flags > 7) {
            throw ModelDecodeError(ModelDecodeErrorKind::Opcode, "Invalid native model vertex flags");
        }

        if (flags & 1) {
            x += xData.readSignedSmart();
        }

        if (flags & 2) {
            y += yData.readSignedSmart();
        }

        if (flags & 4) {
            z += zData.readSignedSmart();
        }

        vertex.x = static_cast<float>(x);
        vertex.y = static_cast<float>(y);
        vertex.z = static_cast<float>(z);

        if (vertexSkin == 1) {
            vertex.skin = vertexSkins.readU8();
        }
    }


    // Faces

    std::uint32_t a = 0;
    std::uint32_t b = 0;
    std::uint32_t c = 0;

    int last = 0;

    auto index = [&] {
        last += faceData.readSignedSmart();
        if (last < 0 || last >= vertexCount) {
            throw ModelDecodeError(ModelDecodeErrorKind::Reference, "Native model face references an invalid vertex");
        }

        return static_cast<std::uint32_t>(
            last
        );
    };

    for (Face& face : model.faces) {
        switch (faceTypes.readU8()) {
            case 1:
                a = index();
                b = index();
                c = index();
                break;

            case 2:
                b = c;
                c = index();
                break;

            case 3:
                a = c;
                c = index();
                break;

            case 4:
                std::swap(a, b);
                c = index();
                break;

            default:
                throw ModelDecodeError(ModelDecodeErrorKind::Opcode, "Invalid native model triangle opcode");
        }

        if (a >= vertexCount || b >= vertexCount || c >= vertexCount) {
            throw ModelDecodeError(ModelDecodeErrorKind::Reference, "Native model face references an invalid vertex");
        }
        face.a = a;
        face.b = b;
        face.c = c;
        face.color = faceColors.readU16();

        face.priority =
            priority == 255
                ? facePriorities.readU8()
                : priority;

        if (alpha == 1) {
            face.alpha = faceAlphas.readU8();
        }

        if (faceSkin == 1) {
            face.skin = faceSkins.readU8();
        }

        if (texture == 1) {
            const auto info =
                faceTextures.readU8();

            face.renderType = info & 1;

            if (info & 2) {
                face.textureId = face.color;
                face.textureMappingIndex =
                    static_cast<std::uint32_t>(
                        info >> 2
                    );
                if (*face.textureMappingIndex >= textureMappingCount) {
                    throw ModelDecodeError(ModelDecodeErrorKind::Reference, "Native model face references an invalid texture mapping");
                }
            }
        }
    }


    // Texture mappings

    for (TextureMapping& mapping : model.textureMappings) {
        mapping.originVertex = textureTriangles.readU16();
        mapping.uVertex = textureTriangles.readU16();
        mapping.vVertex = textureTriangles.readU16();
        if (mapping.originVertex >= vertexCount || mapping.uVertex >= vertexCount || mapping.vVertex >= vertexCount) {
            throw ModelDecodeError(ModelDecodeErrorKind::Reference, "Native model texture mapping references an invalid vertex");
        }
    }

    if (!faceData.atEnd() || !xData.atEnd() || !yData.atEnd() || !zData.atEnd()) {
        throw ModelDecodeError(ModelDecodeErrorKind::Layout, "Native model delta stream has trailing bytes");
    }

    if (layout)
        layout->add(
            "Footer",
            payload.size() - FooterSize,
            FooterSize);

    return model;
} catch (const std::out_of_range&) {
    throw ModelDecodeError(ModelDecodeErrorKind::Layout, "Native model delta stream is truncated");
}

}
