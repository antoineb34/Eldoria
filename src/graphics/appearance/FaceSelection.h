#pragma once

#include "assets/model/Model.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace eld::graphics {

class FaceSelection {
public:
    using Model = assets::model::Model;
    using Face = assets::model::Face;
    using Indices = std::vector<std::uint32_t>;

    static Indices component(
        const Model& model,
        std::uint16_t modelId
    ) {
        return select(model, [=](const Face& face) {
            return face.provenance &&
                   face.provenance->modelId == modelId;
        });
    }

    static Indices texture(
        const Model& model,
        std::uint16_t textureId
    ) {
        return select(model, [=](const Face& face) {
            return face.textureId &&
                   *face.textureId == textureId;
        });
    }

    static Indices color(
        const Model& model,
        std::uint16_t color
    ) {
        return select(model, [=](const Face& face) {
            return face.color == color;
        });
    }

    static Indices recolor(
        const Model& model,
        std::uint16_t source,
        std::uint16_t destination
    ) {
        return select(model, [=](const Face& face) {
            return face.provenance &&
                   face.provenance->originalColor == source &&
                   face.color == destination;
        });
    }

private:
    template<class Predicate>
    static Indices select(
        const Model& model,
        Predicate predicate
    ) {
        Indices result;

        for (std::size_t i = 0; i < model.faces.size(); ++i) {
            if (predicate(model.faces[i]))
                result.push_back(
                    static_cast<std::uint32_t>(i));
        }

        return result;
    }
};

} // namespace eld::graphics
