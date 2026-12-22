#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <utility>

#include "appearance/NpcAppearanceBuilder.h"
#include "render/model/RenderModel.h"

namespace eld::elforge {

// A transient tint goes through the normal depth test, masking and pose.
// A screen-space outline would show hidden faces through nearer geometry.
class NpcSurfacePreview {
public:
    struct Selection {
        std::uint16_t slot;
        bool dialogueHead;
        std::optional<std::uint32_t> face;
        std::array<float,3> color;
        float opacity;
        bool operator==(const Selection&) const = default;
    };

    std::shared_ptr<const render::RenderModel> highlight(
        const assets::model::Model& assembled,
        const std::shared_ptr<const render::RenderModel>& model, const Selection& selected) {
        if (!model || selected.opacity <= 0.f) return model;
        if (source_.lock() == model && selection_ == selected) return preview_;

        auto copy = *model;
        MaterialMap tinted;
        for (auto& mesh : copy.meshes) {
            // Keep submission order and priority. A highlighted texture may
            // split a range shared with an unselected occurrence.
            const auto ranges = std::exchange(mesh.sections,{});
            for (const auto& range : ranges) {
                const auto end = range.firstIndex + range.indexCount;
                for (auto first = range.firstIndex; first < end; first += 3) {
                    const auto material = tintTriangle(assembled,selected,mesh,first,
                        range.materialIndex,copy,tinted);
                    if (first == range.firstIndex || mesh.sections.back().materialIndex != material)
                        mesh.sections.push_back({first,3,material,range.depthBias});
                    else mesh.sections.back().indexCount += 3;
                }
            }
        }
        preview_ = render::RenderModel::create(std::move(copy));
        selection_ = selected;
        source_ = model;
        return preview_;
    }

private:
    using MaterialMap = std::map<std::pair<std::uint32_t,bool>,std::uint32_t>;

    static render::RenderMaterial tintTexture(render::RenderMaterial material,
                                              const Selection& selected, float strength) {
        const auto& texture = *material.texture;
        auto rgba = texture.rgba;
        for (std::size_t i=0; i<rgba.size(); i+=4) {
            // Leave alpha untouched so holes in the texture remain holes.
            for (std::size_t c=0; c<3; ++c) {
                const float target = std::clamp(selected.color[c],0.f,1.f)*255.f;
                rgba[i+c] = static_cast<std::uint8_t>(std::lerp(float(rgba[i+c]),target,strength));
            }
        }
        material.texture = render::Texture::create(texture.width,texture.height,std::move(rgba));
        return material;
    }

    static std::uint32_t tintTriangle(const assets::model::Model& assembled, const Selection& selected,
            render::RenderMesh& mesh, std::uint32_t first, std::uint32_t material,
            render::RenderModel& copy, MaterialMap& tinted) {
        const auto triangle = first / 3;
        if (triangle >= mesh.sourceFaceIds.size()) return material;
        const auto surface = graphics::npcSurface(assembled,mesh.sourceFaceIds[triangle]);
        if (!surface || surface->slot != selected.slot || surface->dialogueHead != selected.dialogueHead)
            return material;

        // Emphasize the hit face inside the selected component.
        const bool hit = selected.face == surface->faceIndex;
        const float strength = std::clamp(selected.opacity * (hit ? 3.f : 1.5f),0.f,1.f);
        if (copy.materials.at(material).texture) {
            const auto [it,inserted] = tinted.try_emplace(
                std::pair{material,hit},static_cast<std::uint32_t>(copy.materials.size()));
            if (inserted) copy.materials.push_back(tintTexture(copy.materials[material],selected,strength));
            return it->second;
        }

        // ModelBuilder emits three independent corners per native face.
        for (unsigned j=0; j<3; ++j) {
            auto& color = mesh.vertices.at(mesh.indices.at(first+j)).color;
            color.x = std::lerp(color.x,selected.color[0],strength);
            color.y = std::lerp(color.y,selected.color[1],strength);
            color.z = std::lerp(color.z,selected.color[2],strength);
        }
        return material;
    }

    std::weak_ptr<const render::RenderModel> source_;
    std::optional<Selection> selection_;
    std::shared_ptr<const render::RenderModel> preview_;
};

}
