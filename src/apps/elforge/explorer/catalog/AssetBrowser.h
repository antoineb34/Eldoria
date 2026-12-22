#pragma once

#include "explorer/catalog/AssetCatalog.h"
#include "explorer/CacheExplorerState.h"
#include "relationship/AssetIdentity.h"
#include "ui/IconButton.h"
#include "explorer/AssetNavigation.h"
#include "session/Validation.h"

#include <optional>
#include <algorithm>

#include <imgui.h>
#include <array>
#include <cstdio>
#include <cstring>

namespace eld::elforge {

class AssetBrowser {
public:
    std::string alias(const std::string& key) const { return catalog_.alias(key); }

    void render(CacheExplorerState& state,
                const std::filesystem::path& catalogPath,
                float width, float height, bool compactBrowser = false) {
        ImGui::BeginChild("AssetCatalogBrowser",
                          ImVec2(width, height), true);

        const bool browseStyle=compactBrowser || state.readOnlyViewer;
        try {
            catalog_.open(catalogPath);

            if (browseStyle) renderFamily();
            ImGui::SetNextItemWidth(-1);
            ImGui::InputTextWithHint(
                "##AssetSearch", "Search name, alias or ID...",
                query_.data(), query_.size());

            if (!browseStyle) renderCategories();

            if (!browseStyle)
                renderAlias(state, catalogPath);

            std::vector<const CacheTreeNode*> matches;

            collect(state.rootNode,
                    AssetCatalog::normalize(query_.data()),
                    matches);

            ImGui::TextDisabled("%zu assets", matches.size());
            ImGui::Separator();

            ImGui::BeginChild("AssetResults", ImVec2(0, browseStyle ? -(ImGui::GetFrameHeightWithSpacing()+4.f) : 0.f));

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
            if (browseStyle) renderTextCategories();

        } catch (const std::exception& error) {
            ImGui::TextWrapped("%s", error.what());
        }

        ImGui::EndChild();
    }

    void renderCompactAlias(
        CacheExplorerState& state,
        const std::filesystem::path& catalogPath) {

        if (!kind(state.selection) ||
            state.selection.key.empty())
            return;

        try {
            catalog_.open(catalogPath);

            syncAlias(state.selection.key, catalogPath);
            ImGui::PushID(selectedKey_.c_str());
            ImGui::SetNextItemWidth(std::min(
                100.f, ImGui::GetContentRegionAvail().x));
            const bool enter = ImGui::InputTextWithHint("##InlineAlias", "Alias",
                    alias_.data(), alias_.size(), ImGuiInputTextFlags_EnterReturnsTrue);
            editingAlias_ = ImGui::IsItemActive();
            if (enter) saveAlias(alias_.data());
            if (ImGui::IsItemHovered() && error_.empty())
                ImGui::SetTooltip("Enter to save alias, Escape to cancel");
            if (!error_.empty()) {
                ImGui::SameLine();
                ImGui::TextDisabled("!");
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", error_.c_str());
            }
            ImGui::PopID();
        } catch (const std::exception& error) {
            ImGui::TextDisabled("Alias unavailable");

            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("%s",error.what());
        }
    }

private:
    using Type = CacheTreeNodeType;

    AssetCatalog catalog_;
    std::array<char, 256> query_{};
    std::array<char, 256> alias_{};
    std::string selectedKey_;
    std::filesystem::path selectedCatalog_;
    std::string originalAlias_;
    bool editingAlias_ = false;
    unsigned aliasRevision_ = 0;
    std::string error_;
    using Kind = eld::asset::AssetKind;
    using Category = eld::asset::AssetCategory;

    std::optional<Kind> selectedKind_;
    std::optional<Category> selectedCategory_;

    struct Family {
        Kind kind;
        const char* label;
    };

    static constexpr Family Families[] = {
        {Kind::Npc, "NPCs"},
        {Kind::Location, "Locations"},
        {Kind::Item, "Items"},
        {Kind::SpotAnimation, "Spot animations"},
        {Kind::Region, "Regions"},
        {Kind::Widget, "Interfaces"},

        {Kind::Model, "Models"},
        {Kind::Texture, "Textures"},
        {Kind::FrameSet, "Animation frame sets"},
        {Kind::Sprite, "Sprites"},
        {Kind::TitleSprite, "Title sprites"},
        {Kind::Midi, "Audio"},
        {Kind::Font, "Fonts"},

        {Kind::Sequence, "Sequences"},
        {Kind::IdentityKit, "Identity kits"},
        {Kind::Floor, "Floors"},
        {Kind::Parameter, "Parameters"},
        {Kind::Varbit, "Varbits"},
        {Kind::Varp, "Varps"},
        {Kind::Message, "Messages"},
        {Kind::MessageAnimation, "Message animations"}
    };

    // Translate existing cache-tree presentation types
    // into shared semantic asset kinds.
    template<class Node>
    static std::optional<Kind> kind(const Node& node) {
        switch (node.type) {
            case Type::Npc: return Kind::Npc;
            case Type::Location: return Kind::Location;
            case Type::Item: return Kind::Item;
            case Type::SpotAnimation: return Kind::SpotAnimation;
            case Type::MapRegion: return Kind::Region;
            case Type::Widget: return Kind::Widget;

            case Type::Model: return Kind::Model;
            case Type::Texture: return Kind::Texture;
            case Type::Animation: return Kind::FrameSet;

            case Type::Sprite:
            case Type::SpriteFrame:
            case Type::Image:
                return node.archiveId == 1
                    ? Kind::TitleSprite
                    : Kind::Sprite;

            case Type::Midi: return Kind::Midi;
            case Type::Font: return Kind::Font;

            case Type::Sequence: return Kind::Sequence;
            case Type::IdentityKit: return Kind::IdentityKit;
            case Type::Floor: return Kind::Floor;
            case Type::Parameter: return Kind::Parameter;
            case Type::Varbit: return Kind::Varbit;
            case Type::Varp: return Kind::Varp;
            case Type::Message: return Kind::Message;
            case Type::MessageAnimation:
                return Kind::MessageAnimation;

            default:
                return std::nullopt;
        }
    }

    bool accepts(Kind value) const {
        if (selectedKind_)
            return value == *selectedKind_;

        if (selectedCategory_)
            return eld::asset::category(value) ==
                   *selectedCategory_;

        return true;
    }

    void renderCategories() {
        using I = ui::Icon;

        const float width = std::clamp(
            (ImGui::GetContentRegionAvail().x -
             ImGui::GetStyle().ItemSpacing.x * 3.f) / 4.f,
            18.f, 28.f);

        const ImVec2 size(width,26.f);

        if (ui::iconButton(
                "AllAssets", I::AssetGrid,
                "All assets", size,
                !selectedCategory_)) {
            selectedCategory_.reset();
            selectedKind_.reset();
        }

        const auto group = [&](Category category,
                               I icon,
                               const char* label) {
            ImGui::SameLine();

            if (ui::iconButton(
                    label,icon,label,size,
                    selectedCategory_ == category)) {

                selectedCategory_ = category;
                selectedKind_.reset();
            }
        };

        group(Category::GameAsset,
              I::AssetComposition,"Game assets");

        group(Category::Primitive,
              I::Geometry,"Primitives");

        group(Category::GameData,
              I::Storage,"Game data");

        renderFamily();
    }

    void renderTextCategories() {
        const float available =
            ImGui::GetContentRegionAvail().x;

        const float spacing = 2.f;

        ImGui::PushStyleVar(
            ImGuiStyleVar_ItemSpacing, ImVec2(spacing,2.f));

        ImGui::PushStyleVar(
            ImGuiStyleVar_FramePadding, ImVec2(2.f,3.f));

        const bool compact = available < 205.f;

        const char* labels[] = {
            "All", "Game",
            compact ? "Prim." : "Primitives", "Data"
        };

        const char* tooltips[] = {
            "All assets", "Game assets",
            "Primitives", "Game data"
        };

        const std::optional<Category> categories[] = {
            std::nullopt,
            Category::GameAsset,
            Category::Primitive,
            Category::GameData
        };

        float total = 0.f;
        for (const auto* label : labels)
            total += ImGui::CalcTextSize(label).x + 4.f;

        const float extra = std::max(
            0.f,(available-total-spacing*3.f)/4.f);

        for (int i=0; i<4; ++i) {
            if (i != 0)
                ImGui::SameLine();

            const bool active =
                selectedCategory_ == categories[i];

            ImGui::PushStyleColor(
                ImGuiCol_Button,
                active
                    ? ImGui::GetStyleColorVec4(ImGuiCol_Header)
                    : ImVec4(0,0,0,0));

            const float width =
                ImGui::CalcTextSize(labels[i]).x+4.f+extra;

            if (ImGui::Button(labels[i],ImVec2(width,0))) {
                selectedCategory_ = categories[i];
                selectedKind_.reset();
            }

            ImGui::PopStyleColor();

            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("%s",tooltips[i]);
        }

        ImGui::PopStyleVar(2);
    }

    void renderFamily() {
        const char* preview = "All families";

        if (selectedKind_) {
            for (const auto& family : Families) {
                if (family.kind == *selectedKind_) {
                    preview = family.label;
                    break;
                }
            }
        }

        ImGui::SetNextItemWidth(-1);

        if (ImGui::BeginCombo("##AssetFamily",preview)) {
            if (ImGui::Selectable(
                    "All families",!selectedKind_))
                selectedKind_.reset();

            for (const auto& family : Families) {
                if (selectedCategory_ &&
                    eld::asset::category(family.kind) !=
                        *selectedCategory_)
                    continue;

                if (ImGui::Selectable(
                        family.label,
                        selectedKind_ == family.kind))
                    selectedKind_ = family.kind;
            }

            ImGui::EndCombo();
        }

        ImGui::Separator();
    }

    void collect(
        const CacheTreeNode& node,
        const std::string& query,
        std::vector<const CacheTreeNode*>& result) const {

        const auto type = kind(node);

        if (type && accepts(*type)) {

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

    void loadAlias() {
        ++aliasRevision_;
        originalAlias_ = catalog_.alias(selectedKey_);
        std::snprintf(alias_.data(), alias_.size(), "%s", originalAlias_.c_str());
        editingAlias_ = false;
    }

    void syncAlias(const std::string& key, const std::filesystem::path& path) {
        // Refresh external changes without overwriting text being typed. A
        // subsequent save compares the original value under the writer lock.
        if (selectedKey_ != key || selectedCatalog_ != path) {
            selectedKey_ = key;
            selectedCatalog_ = path;
            loadAlias();
            error_.clear();
        } else if (!editingAlias_ && alias_.data() == originalAlias_ &&
                   catalog_.alias(key) != originalAlias_) {
            loadAlias();
        }
    }

    void saveAlias(const std::string& name) {
        try {
            catalog_.rename(selectedKey_, name, originalAlias_);
            loadAlias();
            error_.clear();
        } catch (const forge::ForgeError& error) {
            if (error.kind() == forge::ErrorKind::Conflict) loadAlias();
            error_ = error.what();
        } catch (const std::exception& error) {
            error_ = error.what();
        }
    }

    void renderAlias(CacheExplorerState& state, const std::filesystem::path& path) {
        const auto& selection = state.selection;

        if (!kind(selection) || selection.key.empty()) return;
        syncAlias(selection.key, path);
        ImGui::PushID(selectedKey_.c_str());
        ImGui::TextWrapped("%s", selection.label.c_str());

        ImGui::SetNextItemWidth(-1);
        ImGui::InputTextWithHint(
            "##AssetAlias", "Optional display name",
            alias_.data(), alias_.size());

        editingAlias_ = ImGui::IsItemActive();
        // A clear pressed before a concurrent update must not erase the
        // newly displayed value when the previous button is released.
        ImGui::PushID(static_cast<int>(aliasRevision_));
        if (ImGui::Button("Save alias")) saveAlias(alias_.data());
        ImGui::SameLine();
        if (ImGui::Button("Clear alias")) saveAlias("");
        ImGui::PopID();
        ImGui::PopID();

        if (!error_.empty())
            ImGui::TextWrapped("%s", error_.c_str());

        ImGui::Separator();
    }

    static void select(CacheExplorerState& state,
                       const CacheTreeNode& node) {
        state.selection = assetnav::selection(node);
    }
};

}
