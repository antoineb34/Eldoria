#pragma once

#include "explorer/AssetNavigation.h"
#include "relationship/AssetRelationships.h"
#include "relationship/ReverseAssetIndex.h"
#include "relationship/AssetAppearance.h"
#include "Assets.h"
#include "ui/IconButton.h"

#include <map>
#include <algorithm>
#include <functional>
#include <cstdint>
#include <SDL3/SDL.h>
#include <imgui.h>
#include <string>
#include <vector>

namespace eld::elforge {

class RelationshipsPanel {
    using K = eld::asset::AssetKind;
    using R = eld::asset::ReferenceRole;
    using S = eld::asset::ReferenceStatus;
    using Identity = eld::asset::AssetIdentity;
    using Reference = eld::asset::AssetReference;

    std::optional<eld::asset::AssetRelationshipsResult> result_;
    std::map<Identity,std::optional<CacheSelection>> navigation_;
    std::optional<eld::asset::AssetAppearanceResult> appearance_;

    static const char* roleName(R role) {
        switch (role) {
            case R::BodyModel: return "Body models";
            case R::HeadModel: return "Head models";
            case R::AdditionalModel: return "Additional models";
            case R::InventoryModel: return "Inventory models";
            case R::MaleModel: return "Male models";
            case R::FemaleModel: return "Female models";
            case R::MaleHeadModel: return "Male head models";
            case R::FemaleHeadModel: return "Female head models";
            case R::LocationModel: return "Location models";
            case R::EffectModel: return "Effect models";
            case R::Texture: return "Textures";
            case R::IdleAnimation: return "Idle animation";
            case R::WalkAnimation: return "Walk animation";
            case R::TurnAroundAnimation: return "Turn around";
            case R::TurnLeftAnimation: return "Turn left";
            case R::TurnRightAnimation: return "Turn right";
            case R::Animation: return "Animations";
            case R::PrimaryFrame: return "Primary frames";
            case R::SecondaryFrame: return "Secondary frames";
            case R::ShieldOverride: return "Shield override";
            case R::WeaponOverride: return "Weapon override";
            case R::OwningFrameSet: return "Owning frame set";
            case R::ContainedFrame: return "Contained frames";
            case R::EmbeddedSkeleton: return "Embedded skeleton";
            case R::RegionLocation: return "Locations";
            case R::UnderlayFloor: return "Underlays";
            case R::OverlayFloor: return "Overlays";
            case R::Morph: return "Morph targets";
            case R::MorphFallback: return "Morph fallback";
            case R::MorphVarbit: return "Morph varbit";
            case R::MorphVarp: return "Morph varp";
            case R::NoteItem: return "Note item";
            case R::NoteTemplate: return "Note template";
            case R::StackVariant: return "Stack variants";
            case R::Variable: return "Variables";
            case R::ChildWidget: return "Child widgets";
            case R::ParentWidget: return "Parent widget";
            case R::HoverWidget: return "Hover widget";
        }

        return "References";
    }

    static const char* statusName(S status) {
        switch (status) {
            case S::Unchecked: return "Unchecked";
            case S::Resolved: return "Resolved";
            case S::Missing: return "Missing";
            case S::Invalid: return "Invalid";
            case S::Unsupported: return "Unsupported";
        }

        return "Unknown";
    }

    static const char* originName(
        eld::asset::ReferenceOrigin origin) {

        using O = eld::asset::ReferenceOrigin;

        switch (origin) {
            case O::Native: return "Native";
            case O::Derived: return "Derived";
            case O::Presentation: return "Presentation";
        }

        return "Unknown";
    }

    const std::optional<CacheSelection>& destination(
        const eld::asset::Assets& assets,
        const CacheTreeNode& root,
        Identity target) {

        if (const auto found = navigation_.find(target);
            found != navigation_.end())
            return found->second;

        std::optional<CacheSelection> selection;

        // Frames and skeletons are embedded components.
        // Navigate to their owning frame-set document.
        Identity document = target;

        if (target.kind == K::Frame) {
            const auto owner =
                assets.frames.owningFrameSet(target.id);

            if (!owner)
                return navigation_.emplace(
                    target,std::nullopt).first->second;

            document = {K::FrameSet,*owner};
        } else if (target.kind == K::Skeleton) {
            document = {K::FrameSet,target.id};
        }

        if (const auto* node = assetnav::find(root,document))
            selection = assetnav::selection(*node);

        return navigation_.emplace(
            target,std::move(selection)).first->second;
    }

    eld::asset::ReverseAssetIndex reverseIndex_;
    std::vector<Identity> reverseQueue_;
    std::size_t reverseCursor_ = 0;
    bool reversePrepared_ = false;
    bool showIncoming_ = false;

    void prepareReverse(const CacheTreeNode& root) {
        std::set<Identity> identities;

        const auto collect = [&](auto&& self,
                                 const CacheTreeNode& node) -> void {
            if (const auto id = assetnav::identity(node))
                identities.insert(*id);

            for (const auto& child : node.children)
                self(self,child);
        };

        collect(collect,root);

        reverseQueue_.assign(
            identities.begin(),identities.end());

        reversePrepared_ = true;
    }

    void advanceReverse(
        const eld::asset::Assets& assets) {

        const eld::asset::AssetRelationships relationships(assets);

        // Incremental indexing avoids one enormous UI stall.
        for (int budget = 0;
             budget < 24 &&
             reverseCursor_ < reverseQueue_.size();
             ++budget) {

            reverseIndex_.add(
                relationships.direct(
                    reverseQueue_[reverseCursor_++]));
        }
    }

    std::optional<std::size_t> selected_;
    std::optional<Identity> hoveredAsset_;
    std::optional<R> filter_;
    bool resetScroll_ = true;

    static bool supportsThumbnail(K kind) {
        switch (kind) {
            case K::Sequence:
            case K::Model:
            case K::Npc:
            case K::Location:
            case K::Item:
            case K::IdentityKit:
            case K::Texture:
            case K::Sprite:
            case K::TitleSprite:
                return true;
            default:
                return false;
        }
    }

public:
    std::optional<Identity> hoveredAsset() const {
        return hoveredAsset_;
    }

    void invalidate() {
        reverseIndex_.clear();
        reverseQueue_.clear();
        reverseCursor_ = 0;
        reversePrepared_ = false;
        resetDocument();
    }

    void resetDocument() {
        hoveredAsset_.reset();
        result_.reset();
        appearance_.reset();
        navigation_.clear();
        selected_.reset();
        filter_.reset();
        resetScroll_ = true;
    }

    using ThumbnailProvider =
        std::function<SDL_Texture*(Identity,bool)>;

    std::optional<CacheSelection> render(
        const eld::asset::Assets& assets,
        const CacheExplorerState& state,
        const ThumbnailProvider& thumbnail,
        const std::function<void(std::uint16_t)>& previewSequence) {

        hoveredAsset_.reset();

        const auto source =
            assetnav::identity(state.selection);

        if (!source) {
            ImGui::TextDisabled("No native asset selected");
            return std::nullopt;
        }

        if (!result_ || result_->source != *source) {
            resetDocument();

            const eld::asset::AssetRelationships
                relationships(assets);

            result_ = relationships.direct(*source,true);

            const eld::asset::AssetAppearance appearance(assets);

            appearance_ = appearance.inspect(*source);

            if (source->kind != K::Model &&
                appearance_->status == S::Resolved) {

                for (const auto& usage : appearance_->textures) {
                    Reference reference{
                        *source,
                        usage.texture,
                        R::Texture,
                        eld::asset::ReferenceOrigin::Derived,
                        std::nullopt,
                        "componentModels.faces.textureId",
                        usage.status,
                        usage.diagnostic
                    };

                    for (const auto& component : usage.components) {
                        if (!reference.diagnostic.empty())
                            reference.diagnostic += "\n";

                        reference.diagnostic +=
                            "Model #"+
                            std::to_string(component.target.id)+
                            " / "+roleName(component.role);

                        if (component.ordinal)
                            reference.diagnostic +=
                                " ["+
                                std::to_string(*component.ordinal)+
                                "]";
                    }

                    result_->references.push_back(
                        std::move(reference));
                }
            }
        }

        int direction = showIncoming_ ? 1 : 0;

        ImGui::SetNextItemWidth(-1.f);

        if (ImGui::Combo(
                "##RelationshipDirection",
                &direction,
                "Uses\0Used by\0")) {

            showIncoming_ = direction == 1;
            filter_.reset();
            selected_.reset();
            resetScroll_ = true;
        }

        if (showIncoming_) {
            if (!reversePrepared_)
                prepareReverse(state.rootNode);

            advanceReverse(assets);

            if (reverseCursor_ < reverseQueue_.size()) {
                const float progress =
                    float(reverseCursor_) /
                    float(reverseQueue_.size());

                ImGui::ProgressBar(
                    progress,ImVec2(-1.f,4.f),"");

                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip(
                        "Indexing %zu / %zu assets",
                        reverseCursor_,reverseQueue_.size());
            }
        }

        auto incoming = eld::asset::AssetRelationshipsResult{*source};

        incoming.status = S::Resolved;
        incoming.complete = false;

        if (showIncoming_) {
            for (const auto& native : reverseIndex_.usedBy(*source)) {
                auto card = native;

                // Presentation direction only. The shared index
                // retains the actual native reference.
                card.source = *source;
                card.target = native.source;
                card.status = S::Resolved;

                card.diagnostic =
                    "Incoming reference from "+
                    std::string(eld::asset::assetKindName(
                        native.source.kind))+
                    " #"+std::to_string(native.source.id);

                incoming.references.push_back(std::move(card));
            }
        }

        const auto& result =
            showIncoming_ ? incoming : *result_;

        if (result.status != S::Resolved) {
            ImGui::TextDisabled(
                "%s",statusName(result.status));

            if (!result.diagnostic.empty())
                ImGui::TextWrapped(
                    "%s",result.diagnostic.c_str());

            return std::nullopt;
        }

        if (result.references.empty()) {
            ImGui::TextDisabled(
                result.complete
                    ? "No direct relationships"
                    : "No supported relationships");

            return std::nullopt;
        }

        std::map<R,std::size_t> roles;

        for (const auto& ref : result.references)
            ++roles[ref.role];

        ImGui::SetNextItemWidth(
            ImGui::GetContentRegionAvail().x);

        if (ImGui::BeginCombo(
                "##RelationshipFilter",
                filter_ ? roleName(*filter_) : "All")) {

            if (ImGui::Selectable(
                    "All relationships",!filter_)) {
                filter_.reset();
                resetScroll_ = true;
            }

            for (const auto& [role,count] : roles) {
                const auto label =
                    std::string(roleName(role)) +
                    " (" + std::to_string(count) + ")";

                if (ImGui::Selectable(
                        label.c_str(),filter_ == role)) {
                    filter_ = role;
                    resetScroll_ = true;
                }
            }

            ImGui::EndCombo();
        }

        ImGui::TextDisabled(
            "%zu references",result.references.size());

        if (!result.complete)
            {
                ImGui::TextDisabled("Partial coverage");

                if (ImGui::IsItemHovered()) {
                    if (showIncoming_) {
                        ImGui::SetTooltip(
                            "%zu indexed assets\n"
                            "%zu sources with incomplete coverage\n"
                            "Unsupported fields are not indexed.",
                            reverseIndex_.indexedCount(),
                            reverseIndex_.incompleteCount());
                    } else {
                        ImGui::SetTooltip(
                            "Some native reference fields "
                            "are not yet interpreted.");
                    }
                }
            }

        std::optional<CacheSelection> requested;

        ImGui::BeginChild(
            "##RelationshipCarousel",
            ImVec2(0,0),false,
            ImGuiWindowFlags_AlwaysVerticalScrollbar);

        if (resetScroll_) {
            ImGui::SetScrollY(0.f);
            resetScroll_ = false;
        }

        const float cardWidth = std::max(
            32.f, ImGui::GetContentRegionAvail().x);

        const float cardHeight = cardWidth;


        for (std::size_t i = 0;
             i < result.references.size(); ++i) {

            const auto& ref = result.references[i];

            if (filter_ && ref.role != *filter_)
                continue;

            ImGui::PushID(static_cast<int>(i));

            const ImVec2 a = ImGui::GetCursorScreenPos();

            const ImVec2 b{
                a.x + cardWidth,
                a.y + cardHeight
            };

            const bool visible =
                ImGui::IsRectVisible(a,b);

            ImGui::InvisibleButton(
                "##AssetCard",
                ImVec2(cardWidth,cardHeight));

            const bool hovered = ImGui::IsItemHovered();
            const bool clicked = ImGui::IsItemClicked();
            const bool active = selected_ == i;

            if (clicked) {
                selected_ = i;

                if (!showIncoming_ && ref.target.kind == K::Sequence &&
                    ref.status == S::Resolved &&
                    !ImGui::IsMouseDoubleClicked(
                        ImGuiMouseButton_Left))
                    previewSequence(ref.target.id);
            }

            if (visible) {
                auto* draw = ImGui::GetWindowDrawList();

                draw->AddRectFilled(
                    a,b,
                    ImGui::GetColorU32(
                        active ? ImGuiCol_Header :
                        hovered ? ImGuiCol_FrameBgHovered :
                                  ImGuiCol_FrameBg),
                    5.f);

                if (active || hovered) {
                    draw->AddRect(
                        a,b,
                        ImGui::GetColorU32(
                            active ? ImGuiCol_CheckMark :
                                     ImGuiCol_Border),
                        5.f);
                }

                const float lineHeight =
                    ImGui::GetTextLineHeight();

                const float imageHeight = cardHeight;

                const ImVec2 imageA = a;
                const ImVec2 imageB = b;

                SDL_Texture* preview = nullptr;

                if (ref.status == S::Resolved &&
                    (supportsThumbnail(ref.target.kind) ||
                     ref.target.kind == K::Sequence) &&
                    imageHeight > 12.f)
                    if (!showIncoming_ || ref.target.kind != K::Sequence)
                        preview = thumbnail(ref.target,hovered);

                if (preview) {
                    const float w =
                        static_cast<float>(preview->w);

                    const float h =
                        static_cast<float>(preview->h);

                    const float scale = std::min(
                        cardWidth/std::max(w,1.f),
                        imageHeight/std::max(h,1.f));

                    const float iw = w*scale;
                    const float ih = h*scale;

                    const ImVec2 p{
                        a.x+(cardWidth-iw)*.5f,
                        imageA.y+(imageHeight-ih)*.5f
                    };

                    draw->AddImage(
                        (ImTextureID)(std::intptr_t)preview,
                        p,ImVec2(p.x+iw,p.y+ih));

                } else if (imageHeight > 12.f) {
                    const std::string fallback =
                        ref.status != S::Resolved
                            ? std::string(statusName(ref.status))
                            : std::string(eld::asset::assetKindName(
                                  ref.target.kind));

                    const auto text =
                        ImGui::CalcTextSize(fallback.c_str());

                    draw->PushClipRect(imageA,imageB,true);

                    draw->AddText(
                        ImVec2(
                            a.x+(cardWidth-text.x)*.5f,
                            imageA.y+
                                (imageHeight-text.y)*.5f),
                        ImGui::GetColorU32(
                            ImGuiCol_TextDisabled),
                        fallback.c_str());

                    draw->PopClipRect();
                }

                // Overlay the labels on the image itself.
                const float captionHeight =
                    lineHeight*2.f+8.f;

                const float captionTop =
                    std::max(a.y,b.y-captionHeight);

                draw->AddRectFilledMultiColor(
                    ImVec2(a.x,captionTop-8.f),b,
                    IM_COL32(0,0,0,0),
                    IM_COL32(0,0,0,0),
                    IM_COL32(0,0,0,230),
                    IM_COL32(0,0,0,230));

                const auto label =
                    std::string(eld::asset::assetKindName(
                        ref.target.kind)) +
                    " #" + std::to_string(ref.target.id);

                draw->PushClipRect(
                    ImVec2(a.x+6.f,a.y),
                    ImVec2(b.x-6.f,b.y),true);

                draw->AddText(
                    ImVec2(a.x+6.f,
                        b.y-lineHeight*2.f-4.f),
                    IM_COL32(245,245,245,255),
                    label.c_str());

                draw->AddText(
                    ImVec2(a.x+6.f,b.y-lineHeight-2.f),
                    IM_COL32(195,195,195,255),
                    roleName(ref.role));

                draw->PopClipRect();
            }

            if (hovered) {
                if (ref.status == S::Resolved)
                    if (!showIncoming_) hoveredAsset_ = ref.target;

                ImGui::BeginTooltip();

                ImGui::Text(
                    "%s #%u",
                    eld::asset::assetKindName(
                        ref.target.kind).data(),
                    unsigned(ref.target.id));

                ImGui::Text(
                    "%s | %s",
                    originName(ref.origin),
                    statusName(ref.status));

                ImGui::Text(
                    "Field: %s",ref.field.c_str());

                if (ref.ordinal)
                    ImGui::Text(
                        "Ordinal: %zu",*ref.ordinal);

                if (!ref.diagnostic.empty())
                    ImGui::TextWrapped(
                        "%s",ref.diagnostic.c_str());

                if (ref.status == S::Resolved) {
                    if (ref.target.kind == K::Sequence)
                        ImGui::TextDisabled(
                            "Click to preview on compatible model");

                    ImGui::TextDisabled(
                        "Double-click to open");
                }

                ImGui::EndTooltip();

                if (ref.status == S::Resolved &&
                    ImGui::IsMouseDoubleClicked(
                        ImGuiMouseButton_Left)) {

                    const auto& target = destination(
                        assets,state.rootNode,ref.target);

                    if (target)
                        requested = *target;
                }
            }

            ImGui::PopID();
        }

        ImGui::EndChild();

        return requested;
    }
};

} // namespace eld::elforge
