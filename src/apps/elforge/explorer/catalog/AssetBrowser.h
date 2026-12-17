#pragma once

#include "explorer/catalog/AssetCatalog.h"
#include "explorer/CacheExplorerState.h"

#include <imgui.h>
#include <array>
#include <cstdio>
#include <cstring>

namespace eld::elforge {

class AssetBrowser {
public:
    void render(CacheExplorerState& state,
                const std::filesystem::path& catalogPath,
                float width, float height) {
        ImGui::BeginChild("AssetCatalogBrowser",
                          ImVec2(width, height), true);

        try {
            catalog_.open(catalogPath);

            ImGui::SetNextItemWidth(-1);
            ImGui::InputTextWithHint(
                "##AssetSearch", "Search name, alias or ID...",
                query_.data(), query_.size());

            const char* categories[] = {
                "All assets", "NPCs", "Objects", "Items",
                "Models", "Animations", "Textures",
                "Sprites", "Regions", "Effects", "Floors"
            };

            ImGui::SetNextItemWidth(-1);
            ImGui::Combo("##AssetCategory", &category_,
                         categories, IM_ARRAYSIZE(categories));

            renderAlias(state);

            std::vector<const CacheTreeNode*> matches;

            collect(state.rootNode,
                    AssetCatalog::normalize(query_.data()),
                    matches);

            ImGui::TextDisabled("%zu assets", matches.size());
            ImGui::Separator();

            ImGui::BeginChild("AssetResults");

            ImGuiListClipper clipper;
            clipper.Begin(static_cast<int>(matches.size()));

            while (clipper.Step()) {
                for (int i = clipper.DisplayStart;
                     i < clipper.DisplayEnd; ++i) {

                    const auto& node = *matches[i];
                    const auto alias = catalog_.alias(node.key);

                    const auto label = alias.empty()
                        ? node.label
                        : alias + " | " + node.label;

                    ImGui::PushID(node.key.c_str());

                    if (ImGui::Selectable(
                            label.c_str(),
                            state.selection.key == node.key))
                        select(state, node);

                    ImGui::PopID();
                }
            }

            ImGui::EndChild();

        } catch (const std::exception& error) {
            ImGui::TextWrapped("%s", error.what());
        }

        ImGui::EndChild();
    }

private:
    using Type = CacheTreeNodeType;

    AssetCatalog catalog_;
    std::array<char, 256> query_{};
    std::array<char, 256> alias_{};
    std::string selectedKey_;
    std::string error_;
    int category_ = 0;

    static int category(Type type) {
        switch (type) {
        case Type::Npc: return 1;
        case Type::Location: return 2;
        case Type::Item: return 3;
        case Type::Model: return 4;
        case Type::Animation:
        case Type::Sequence: return 5;
        case Type::Texture: return 6;
        case Type::Sprite:
        case Type::SpriteFrame:
        case Type::Image: return 7;
        case Type::MapRegion: return 8;
        case Type::SpotAnimation: return 9;
        case Type::Floor: return 10;
        default: return -1;
        }
    }

    void collect(
        const CacheTreeNode& node,
        const std::string& query,
        std::vector<const CacheTreeNode*>& result) const {

        const int type = category(node.type);

        if (type >= 0 &&
            (category_ == 0 || category_ == type)) {

            const auto text = AssetCatalog::normalize(
                node.label + " " + node.name + " " +
                catalog_.alias(node.key) + " " +
                node.key);

            if (query.empty() ||
                text.find(query) != std::string::npos)
                result.push_back(&node);
        }

        for (const auto& child : node.children)
            collect(child, query, result);
    }

    void renderAlias(CacheExplorerState& state) {
        const auto& selection = state.selection;

        if (category(selection.type) < 0 ||
            selection.key.empty())
            return;

        if (selectedKey_ != selection.key) {
            selectedKey_ = selection.key;
            const auto name = catalog_.alias(selectedKey_);

            std::snprintf(alias_.data(), alias_.size(),
                          "%s", name.c_str());

            error_.clear();
        }

        ImGui::TextWrapped("%s", selection.label.c_str());

        ImGui::SetNextItemWidth(-1);
        ImGui::InputTextWithHint(
            "##AssetAlias", "Optional display name",
            alias_.data(), alias_.size());

        if (ImGui::Button("Save alias")) {
            try {
                catalog_.rename(selectedKey_, alias_.data());
                error_.clear();
            } catch (const std::exception& error) {
                error_ = error.what();
            }
        }

        ImGui::SameLine();

        if (ImGui::Button("Clear alias")) {
            try {
                catalog_.rename(selectedKey_, "");
                alias_.fill(0);
                error_.clear();
            } catch (const std::exception& error) {
                error_ = error.what();
            }
        }

        if (!error_.empty())
            ImGui::TextWrapped("%s", error_.c_str());

        ImGui::Separator();
    }

    static void select(CacheExplorerState& state,
                       const CacheTreeNode& node) {
        auto& s = state.selection;

        s.type = node.type;
        s.label = node.label;
        s.key = node.key;
        s.name = node.name;
        s.frameId = node.frameId;
        s.definitionId = node.definitionId;
        s.regionId = node.regionId;
        s.terrainFileId = node.terrainFileId;
        s.locationFileId = node.locationFileId;
        s.indexId = node.indexId;
        s.archiveId = node.archiveId;
        s.fileId = node.fileId;
    }
};

}
