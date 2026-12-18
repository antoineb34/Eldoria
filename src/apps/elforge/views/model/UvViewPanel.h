#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <set>
#include <string>
#include <vector>

#include <imgui.h>
#include "ui/IconButton.h"

#include "render/texture/Texture.h"

#include "explorer/CacheExplorerState.h"

namespace eld::elforge {

class UvViewPanel {
    struct Triangle {
        std::size_t face;
        int texture;
        std::array<ImVec2, 3> uv;
    };

public:
    void render(CacheExplorerState& state) {
        if (!state.activeModel || !state.activeRenderModel)
            return;

        const auto& native = *state.activeModel;
        const auto& rendered = *state.activeRenderModel;

        if (assetKey_ != state.selection.key) {
            assetKey_ = state.selection.key;
            initialTextureSelected_ = false;
            textureFilter_ = -1;
            selectedFace_ = -1;
            resetView();
        }

        // ModelBuilder emits one triangle per native face,
        // in the same order, into a single render mesh.
        if (rendered.meshes.size() != 1) {
            ImGui::TextDisabled(
                "UV inspection requires a native render mesh.");
            return;
        }

        const auto& mesh = rendered.meshes.front();

        if (mesh.indices.size() != native.faces.size() * 3) {
            ImGui::TextDisabled(
                "Native/render face correspondence unavailable.");
            return;
        }

        std::vector<Triangle> triangles;
        std::set<int> textures;

        for (std::size_t i = 0; i < native.faces.size(); ++i) {
            const auto& face = native.faces[i];

            // Untextured faces have fallback coordinates,
            // not meaningful native texture mappings.
            if (!face.textureId)
                continue;

            Triangle triangle{};
            triangle.face = i;
            triangle.texture =
                static_cast<int>(*face.textureId);

            bool valid = true;

            for (std::size_t c = 0; c < 3; ++c) {
                const auto index = mesh.indices[i * 3 + c];

                if (index >= mesh.vertices.size()) {
                    valid = false;
                    break;
                }

                const auto& uv = mesh.vertices[index].uv;

                if (!std::isfinite(uv.x) ||
                    !std::isfinite(uv.y)) {
                    valid = false;
                    break;
                }

                triangle.uv[c] = ImVec2(uv.x, uv.y);
            }

            if (!valid)
                continue;

            textures.insert(triangle.texture);
            triangles.push_back(triangle);
        }

        ImGui::TextUnformatted("TEXTURE MAPPING");
        ImGui::SameLine();
        ImGui::TextDisabled(
            "%zu faces", triangles.size());

        if (triangles.empty()) {
            ImGui::Separator();
            ImGui::TextWrapped(
                "This model has no textured faces.");
            return;
        }

        if (textureFilter_ != -1 &&
            !textures.contains(textureFilter_)) {
            textureFilter_ = -1;
            selectedFace_ = -1;
        }

        if (textureFilter_ < 0 &&
            !initialTextureSelected_) {
            textureFilter_ = *textures.begin();
            initialTextureSelected_ = true;
        }

        const std::string filterLabel =
            textureFilter_ < 0
                ? "All textures"
                : "Texture " +
                    std::to_string(textureFilter_);

        ImGui::SetNextItemWidth(-1);

        if (ImGui::BeginCombo(
                "##UvTexture", filterLabel.c_str())) {

            if (ImGui::Selectable(
                    "All textures", textureFilter_ == -1)) {
                textureFilter_ = -1;
                selectedFace_ = -1;
            }

            for (int texture : textures) {
                const auto label =
                    "Texture " + std::to_string(texture);

                if (ImGui::Selectable(
                        label.c_str(),
                        textureFilter_ == texture)) {
                    textureFilter_ = texture;
                    selectedFace_ = -1;
                }
            }

            ImGui::EndCombo();
        }

        const auto visible = [&](const Triangle& triangle) {
            return textureFilter_ < 0 ||
                triangle.texture == textureFilter_;
        };

        std::shared_ptr<const eld::render::Texture>
            backgroundTexture;

        if (textureFilter_ >= 0) {
            for (const auto& triangle : triangles) {
                if (triangle.texture != textureFilter_)
                    continue;

                const auto firstIndex = triangle.face * 3;

                for (const auto& section : mesh.sections) {
                    if (firstIndex < section.firstIndex ||
                        firstIndex - section.firstIndex >=
                            section.indexCount)
                        continue;

                    if (section.materialIndex <
                        rendered.materials.size()) {
                        backgroundTexture =
                            rendered.materials[
                                section.materialIndex
                            ].texture;
                    }

                    break;
                }

                if (backgroundTexture)
                    break;
            }
        }

        if (backgroundTexture) {
            ImGui::TextDisabled(
                "%u x %u | RGBA",
                backgroundTexture->width,
                backgroundTexture->height);
        } else if (textureFilter_ >= 0) {
            ImGui::TextDisabled(
                "Texture unavailable in render material");
        } else {
            ImGui::TextDisabled(
                "Select one texture to display its pixels");
        }

        ImGui::BeginChild(
            "##UvContent", ImVec2(-38.f,0), false);

        const float width = std::max(
            1.f, ImGui::GetContentRegionAvail().x);

        const float height = std::max(
            160.f,
            ImGui::GetContentRegionAvail().y - 180.f);

        const ImVec2 origin = ImGui::GetCursorScreenPos();
        const ImVec2 size(width, height);
        const ImVec2 middle(
            origin.x + width * 0.5f,
            origin.y + height * 0.5f);

        ImGui::InvisibleButton(
            "##UvCanvas", size,
            ImGuiButtonFlags_MouseButtonLeft |
            ImGuiButtonFlags_MouseButtonMiddle);

        const bool hovered = ImGui::IsItemHovered();
        const auto& io = ImGui::GetIO();

        const float baseScale =
            std::max(1.f, std::min(width, height) * 0.8f);

        if (hovered && io.MouseWheel != 0.f) {
            const float oldScale = baseScale * zoom_;

            const ImVec2 mouseUv(
                center_.x +
                    (io.MousePos.x - middle.x) / oldScale,
                center_.y -
                    (io.MousePos.y - middle.y) / oldScale);

            zoom_ = std::clamp(
                zoom_ * std::pow(1.15f, io.MouseWheel),
                0.0001f, 32.f);

            const float newScale = baseScale * zoom_;

            center_.x = mouseUv.x -
                (io.MousePos.x - middle.x) / newScale;

            center_.y = mouseUv.y +
                (io.MousePos.y - middle.y) / newScale;
        }

        const float scale = baseScale * zoom_;

        if (ImGui::IsItemActive() &&
            ImGui::IsMouseDragging(ImGuiMouseButton_Middle)) {
            center_.x -= io.MouseDelta.x / scale;
            center_.y += io.MouseDelta.y / scale;
        }

        const auto project = [&](ImVec2 uv) {
            return ImVec2(
                middle.x + (uv.x - center_.x) * scale,
                middle.y - (uv.y - center_.y) * scale);
        };

        const auto cross = [](ImVec2 a, ImVec2 b, ImVec2 p) {
            return (b.x - a.x) * (p.y - a.y) -
                   (b.y - a.y) * (p.x - a.x);
        };

        // Pick the smallest overlapping UV triangle.
        if (hovered &&
            ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {

            selectedFace_ = -1;
            float bestArea = 1e30f;

            for (const auto& triangle : triangles) {
                if (!visible(triangle))
                    continue;

                const auto a = project(triangle.uv[0]);
                const auto b = project(triangle.uv[1]);
                const auto c = project(triangle.uv[2]);

                const float area = std::abs(cross(a, b, c));

                if (area < 0.001f || area >= bestArea)
                    continue;

                const float d1 = cross(a, b, io.MousePos);
                const float d2 = cross(b, c, io.MousePos);
                const float d3 = cross(c, a, io.MousePos);

                if ((d1 >= 0 && d2 >= 0 && d3 >= 0) ||
                    (d1 <= 0 && d2 <= 0 && d3 <= 0)) {
                    selectedFace_ =
                        static_cast<int>(triangle.face);
                    bestArea = area;
                }
            }
        }

        auto* draw = ImGui::GetWindowDrawList();

        const ImVec2 end(
            origin.x + width, origin.y + height);

        draw->PushClipRect(origin, end, true);

        draw->AddRectFilled(
            origin, end, IM_COL32(20, 22, 25, 255));

        const auto unitMin = project(ImVec2(0, 1));
        const auto unitMax = project(ImVec2(1, 0));

        // Checkerboard represents the normalized UV domain,
        // not a decoded texture.
        for (int y = 0; y < 8; ++y) {
            for (int x = 0; x < 8; ++x) {
                const auto a = project(
                    ImVec2(x / 8.f, (y + 1) / 8.f));

                const auto b = project(
                    ImVec2((x + 1) / 8.f, y / 8.f));

                draw->AddRectFilled(
                    a, b,
                    (x + y) % 2
                        ? IM_COL32(39, 43, 48, 255)
                        : IM_COL32(49, 54, 60, 255));
            }
        }

        if (showTexture_ && backgroundTexture) {
            const auto& texture = *backgroundTexture;

            // Bound draw-list complexity for large textures.
            constexpr unsigned MaxDimension = 128;

            const unsigned columns =
                std::min(texture.width, MaxDimension);

            const unsigned rows =
                std::min(texture.height, MaxDimension);

            for (unsigned y = 0; y < rows; ++y) {
                const unsigned sourceY =
                    y * texture.height / rows;

                for (unsigned x = 0; x < columns; ++x) {
                    const unsigned sourceX =
                        x * texture.width / columns;

                    const std::size_t offset =
                        (static_cast<std::size_t>(sourceY) *
                            texture.width + sourceX) * 4;

                    if (offset + 3 >= texture.rgba.size())
                        continue;

                    const auto* rgba =
                        texture.rgba.data() + offset;

                    if (rgba[3] == 0)
                        continue;

                    const auto a = project(ImVec2(
                        static_cast<float>(x) / columns,
                        1.f - static_cast<float>(y) / rows));

                    const auto b = project(ImVec2(
                        static_cast<float>(x + 1) / columns,
                        1.f - static_cast<float>(y + 1) / rows));

                    if (b.x < origin.x ||
                        b.y < origin.y ||
                        a.x > end.x ||
                        a.y > end.y)
                        continue;

                    draw->AddRectFilled(
                        a, b,
                        IM_COL32(
                            rgba[0], rgba[1],
                            rgba[2], rgba[3]));
                }
            }
        }

        if (showGrid_) {
            for (int i = 0; i <= 8; ++i) {
                const float t = i / 8.f;

                draw->AddLine(
                    project(ImVec2(t, 0)),
                    project(ImVec2(t, 1)),
                    IM_COL32(100, 110, 120, 65));

                draw->AddLine(
                    project(ImVec2(0, t)),
                    project(ImVec2(1, t)),
                    IM_COL32(100, 110, 120, 65));
            }
        }

        draw->AddRect(
            unitMin, unitMax,
            IM_COL32(130, 145, 160, 255));

        const Triangle* selected = nullptr;

        for (const auto& triangle : triangles) {
            if (!visible(triangle))
                continue;

            if (static_cast<int>(triangle.face) ==
                selectedFace_) {
                selected = &triangle;
                continue;
            }

            const auto a = project(triangle.uv[0]);
            const auto b = project(triangle.uv[1]);
            const auto c = project(triangle.uv[2]);

            if (showEdges_) {
                if (contrastOutline_)
                    draw->AddTriangle(
                        a,b,c,IM_COL32(0,0,0,235),3.f);

                draw->AddTriangle(
                    a,b,c,
                    ImGui::ColorConvertFloat4ToU32(edgeColor_),
                    1.25f);
            }

            if (showVertices_) {
                for (auto p : {a,b,c}) {
                    if (contrastOutline_)
                        draw->AddCircleFilled(
                            p,3.5f,IM_COL32(0,0,0,255));

                    draw->AddCircleFilled(
                        p,2.f,
                        ImGui::ColorConvertFloat4ToU32(vertexColor_));
                }
            }
        }

        if (selected) {
            const auto a = project(selected->uv[0]);
            const auto b = project(selected->uv[1]);
            const auto c = project(selected->uv[2]);

            auto fill = selectionColor_;
            fill.w = .22f;

            draw->AddTriangleFilled(
                a,b,c,ImGui::ColorConvertFloat4ToU32(fill));

            if (contrastOutline_)
                draw->AddTriangle(
                    a,b,c,IM_COL32(0,0,0,255),4.5f);

            draw->AddTriangle(
                a,b,c,
                ImGui::ColorConvertFloat4ToU32(selectionColor_),
                2.f);

            const ImVec2 points[] = {a, b, c};

            for (int i = 0; i < 3; ++i) {
                const char label[] = {
                    static_cast<char>('A' + i), '\0'};

                draw->AddCircleFilled(
                    points[i], 3.f,
                    ImGui::ColorConvertFloat4ToU32(selectionColor_));

                draw->AddText(
                    ImVec2(points[i].x + 5, points[i].y),
                    ImGui::ColorConvertFloat4ToU32(selectionColor_),
                    label);
            }
        }

        draw->AddText(
            ImVec2(origin.x + 8, origin.y + 8),
            IM_COL32(160, 175, 190, 255),
            "UV / rest pose");

        draw->PopClipRect();

        ImGui::TextDisabled(
            "Wheel: zoom | Middle drag: pan");

        ImGui::Separator();

        if (selected) {
            state.viewerSelectedFace =
                static_cast<int>(selected->face);

            ImGui::Text(
                "Face %zu / Texture %d",
                selected->face, selected->texture);

            const auto& face =
                native.faces[selected->face];

            ImGui::TextDisabled(
                "Native vertices: %u / %u / %u",
                static_cast<unsigned>(face.a),
                static_cast<unsigned>(face.b),
                static_cast<unsigned>(face.c));

            if (face.textureMappingIndex) {
                const auto index = *face.textureMappingIndex;

                ImGui::TextDisabled(
                    "Mapping index: %u",
                    static_cast<unsigned>(index));

                if (index < native.textureMappings.size()) {
                    const auto& mapping =
                        native.textureMappings[index];

                    ImGui::TextDisabled(
                        "Basis: %u / %u / %u",
                        static_cast<unsigned>(mapping.originVertex),
                        static_cast<unsigned>(mapping.uVertex),
                        static_cast<unsigned>(mapping.vVertex));
                }
            } else {
                ImGui::TextDisabled(
                    "Mapping: default triangle");
            }

            if (ImGui::BeginTable(
                    "UvCoordinates", 3,
                    ImGuiTableFlags_RowBg |
                    ImGuiTableFlags_BordersInnerV)) {

                ImGui::TableSetupColumn("Corner");
                ImGui::TableSetupColumn("U");
                ImGui::TableSetupColumn("V");
                ImGui::TableHeadersRow();

                for (int i = 0; i < 3; ++i) {
                    ImGui::TableNextRow();

                    ImGui::TableSetColumnIndex(0);
                    ImGui::Text("%c", 'A' + i);

                    ImGui::TableSetColumnIndex(1);
                    ImGui::Text("%.6f", selected->uv[i].x);

                    ImGui::TableSetColumnIndex(2);
                    ImGui::Text("%.6f", selected->uv[i].y);
                }

                ImGui::EndTable();
            }
        } else {
            ImGui::TextDisabled(
                "Select a triangle to inspect coordinates.");
        }
        ImGui::EndChild();
        ImGui::SameLine();

        ImGui::BeginChild(
            "##UvTools",ImVec2(34.f,0),false);

        const auto toggle = [](const char* id, ui::Icon icon,
                               const char* label, bool& value) {
            if (ui::iconButton(id,icon,label,ImVec2(26,24),value))
                value = !value;


        };

        toggle("UVTexture",ui::Icon::Image,"Texture",showTexture_);
        toggle("UVEdges",ui::Icon::Edges,"UV edges",showEdges_);
        toggle("UVGrid",ui::Icon::Grid,"UV grid",showGrid_);
        toggle("UVVertices",ui::Icon::Vertices,"UV vertices",showVertices_);

        if (ui::iconButton(
                "UVColors",ui::Icon::Materials,
                "Overlay colors",ImVec2(26,24)))
            ImGui::OpenPopup("UVColorSettings");

        if (ImGui::BeginPopup("UVColorSettings")) {
            ImGui::TextUnformatted("Overlay colors");
            ImGui::Separator();

            ImGui::ColorEdit3(
                "Edges",&edgeColor_.x,
                ImGuiColorEditFlags_NoInputs);

            ImGui::ColorEdit3(
                "Vertices",&vertexColor_.x,
                ImGuiColorEditFlags_NoInputs);

            ImGui::ColorEdit3(
                "Selection",&selectionColor_.x,
                ImGuiColorEditFlags_NoInputs);

            ImGui::Checkbox(
                "Contrast outline",&contrastOutline_);

            if (ImGui::SmallButton("Cyan"))
                edgeColor_ = ImVec4(.4f,.9f,1.f,1.f);

            ImGui::SameLine();

            if (ImGui::SmallButton("Magenta"))
                edgeColor_ = ImVec4(1.f,.3f,.85f,1.f);

            ImGui::SameLine();

            if (ImGui::SmallButton("Lime"))
                edgeColor_ = ImVec4(.7f,1.f,.25f,1.f);

            ImGui::EndPopup();
        }

        if (ui::iconButton("FitUV",ui::Icon::Focus,"Fit UV mapping",ImVec2(26,24))) {
            float minU = 0.f, minV = 0.f;
            float maxU = 1.f, maxV = 1.f;

            for (const auto& triangle : triangles) {
                if (!visible(triangle))
                    continue;

                for (const auto& uv : triangle.uv) {
                    minU = std::min(minU, uv.x);
                    minV = std::min(minV, uv.y);
                    maxU = std::max(maxU, uv.x);
                    maxV = std::max(maxV, uv.y);
                }
            }

            zoom_ = std::clamp(
                0.9f / std::max(maxU - minU, maxV - minV),
                0.0001f, 32.f);

            center_ = ImVec2(
                (minU + maxU) * 0.5f,
                (minV + maxV) * 0.5f);
        }




        if (ui::iconButton(
                "ResetUV",ui::Icon::Restart,
                "Reset UV camera",ImVec2(26,24)))
            resetView();

        ImGui::EndChild();

    }

private:
    void resetView() {
        zoom_ = 1.f;
        center_ = ImVec2(0.5f, 0.5f);
    }

    std::string assetKey_;
    int textureFilter_ = -1;
    int selectedFace_ = -1;
    float zoom_ = 1.f;
    ImVec2 center_{0.5f, 0.5f};
    bool initialTextureSelected_ = false;
    bool showTexture_ = true;
    bool showEdges_ = true;
    bool showGrid_ = true;
    bool showVertices_ = true;
    bool contrastOutline_ = true;

    ImVec4 edgeColor_{.4f,.9f,1.f,1.f};
    ImVec4 vertexColor_{1.f,1.f,1.f,1.f};
    ImVec4 selectionColor_{1.f,.7f,.2f,1.f};
};

} // namespace eld::elforge
