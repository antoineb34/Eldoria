#include "explorer/CacheExplorer.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <mutex>
#include <span>
#include <stdexcept>
#include <string_view>

#include <imgui.h>
#include <nlohmann/json.hpp>
#if __has_include(<SDL3/SDL_dialog.h>)
#include <SDL3/SDL_dialog.h>
#include <SDL3/SDL_error.h>
#endif

#include "authoring/definition/DefinitionProperties.h"
#include "explorer/AssetNavigation.h"
#include "live/AssetActions.h"
#include "inspection/AssetCapabilities.h"
#include "live/LiveWorkspace.h"

namespace eld::elforge {
namespace {
using Json = nlohmann::json;
using T = CacheTreeNodeType;

struct Choice {
    const char* value;
    const char* label;
};

// Only expose families with a document presenter. The title JPEG is a
// source for a new sprite, never an editable destination in this profile.
constexpr Choice Families[] = {
    {"model","Model"}, {"texture","Texture"}, {"sprite","Sprite"}, {"region","Map region"},
    {"frame_set","Frame set"}, {"npc","NPC"}, {"location","Scenery"}, {"item","Item"},
    {"floor","Floor"}, {"identity_kit","Identity kit"}, {"sequence","Sequence"},
    {"spot_animation","Spot animation"}, {"parameter","Parameter"}, {"varbit","Varbit"}, {"varp","Varp"}
};
static_assert([] {
    for (const auto& entry : forge::NativeCapabilities) {
        const auto count = std::ranges::count(Families,entry.family,&Choice::value);
        if (count != (entry.create ? 1 : 0)) return false;
    }
    for (const auto& choice : Families)
        if (!forge::assetCapability(choice.value)) return false;
    return true;
}(), "Review the New asset menu when changing a family capability");

constexpr Choice Shapes[] = {
    {"","Empty model"}, {"held","Held weapon from model"}, {"cube","Cube"}, {"plane","Plane"}, {"sphere","Sphere"},
    {"cylinder","Cylinder"}, {"cone","Cone"}, {"torus","Torus"}
};
constexpr Choice Formats[] = {
    {"obj","Wavefront OBJ"}, {"png","PNG image"}, {"native","Native 317 bytes"},
    {"recipe","Forge recipe (JSON)"}, {"mid","Normalized MIDI"}, {"dump","Hex dump"}
};

std::string selectedFamily(const CacheSelection& selection) {
    if (const auto family = editableDefinitionFamily(selection.type))
        return std::string(forge::definitionFamilyName(*family));
    switch (selection.type) {
    case T::Model: return "model";
    case T::Texture: return "texture";
    case T::Sprite: case T::SpriteFrame: return "sprite";
    case T::Animation: return "frame_set";
    case T::MapRegion: return "region";
    case T::Message: return "message";
    case T::MessageAnimation: return "message_animation";
    case T::Midi: return "midi";
    case T::File: case T::ArchiveFile: case T::Archive: return "binary";
    case T::Image:
        if (selection.archiveId == 1 && selection.name == "title.dat") return "title";
        break;
    default: break;
    }
    return {};
}

bool choose(const char* label, std::string& value, std::span<const Choice> choices, auto allowed) {
    const auto current = std::ranges::find(choices,value,&Choice::value);
    bool changed = false;
    ImGui::TextUnformatted(label);
    ImGui::PushID(label);
    if (ImGui::BeginCombo("##Choice",current == choices.end() ? "Choose…" : current->label)) {
        for (const auto& choice : choices) {
            if (!allowed(std::string_view(choice.value))) continue;
            const bool active = value == choice.value;
            if (ImGui::Selectable(choice.label,active)) {
                value = choice.value;
                changed = !active;
            }
            if (active) ImGui::SetItemDefaultFocus();
        }
        ImGui::EndCombo();
    }
    ImGui::PopID();
    return changed;
}

bool importable(std::string_view family) {
    const auto* capability = forge::assetCapability(family);
    return capability && capability->importFile;
}

bool image(std::string_view family) {
    return family == "sprite" || family == "texture" || family == "title";
}

// The OS picker can finish on another thread after the modal or editor has
// closed. Its callback owns just a result mailbox, never editor state.
struct FileChoice {
    std::mutex mutex;
    std::string path;
    std::string error;
    bool ready = false;
};

#if __has_include(<SDL3/SDL_dialog.h>)
void SDLCALL fileChosen(void* data, const char* const* files, int) {
    std::unique_ptr<std::shared_ptr<FileChoice>> result(static_cast<std::shared_ptr<FileChoice>*>(data));
    auto& choice = **result;
    std::lock_guard lock(choice.mutex);
    if (!files) choice.error = SDL_GetError();
    else if (files[0]) choice.path = files[0];
    choice.ready = true;
}
#endif

struct FileField {
    std::array<char,4096> text{};
    std::shared_ptr<FileChoice> pending;

    void render(const char* label, const char* hint, [[maybe_unused]] bool save, std::string& error) {
        if (pending) {
            const auto result = pending;
            std::lock_guard lock(result->mutex);
            if (result->ready) {
                error = result->error;
                if (result->path.size() >= text.size()) error = "The selected path is too long.";
                else if (!result->path.empty()) {
                    std::copy(result->path.begin(),result->path.end(),text.begin());
                    text[result->path.size()] = '\0';
                }
                pending.reset();
            }
        }
        ImGui::TextUnformatted(label);
        ImGui::PushID(label);
        ImGui::BeginDisabled(bool(pending));
#if __has_include(<SDL3/SDL_dialog.h>)
        const float button = ImGui::CalcTextSize("Browse…").x + ImGui::GetStyle().FramePadding.x*2;
        ImGui::SetNextItemWidth(-button-ImGui::GetStyle().ItemSpacing.x);
#endif
        ImGui::InputTextWithHint("##Path",hint,text.data(),text.size());
#if __has_include(<SDL3/SDL_dialog.h>)
        ImGui::SameLine();
        if (ImGui::Button("Browse…")) {
            pending = std::make_shared<FileChoice>();
            auto* result = new std::shared_ptr<FileChoice>(pending);
            if (save) SDL_ShowSaveFileDialog(fileChosen,result,nullptr,nullptr,0,nullptr);
            else SDL_ShowOpenFileDialog(fileChosen,result,nullptr,nullptr,0,nullptr,false);
        }
#endif
        ImGui::EndDisabled();
        ImGui::PopID();
    }
};
} // namespace

struct AssetActionDialog {
    std::string action, family, primitive, format, error;
    CacheSelection source;
    std::optional<std::string> sourceDraft;
    std::optional<std::uint64_t> revision, projectRevision;
    std::array<char,65> draft{};
    std::array<char,128> sprite{};
    std::array<char,128> itemName{};
    int model = -1;
    bool itemFromModel = false;
    bool weapon = false;
    bool customWear = false;
    int wearModels[2]{-1,-1};
    int wearOffsets[2]{};
    int referenceItem = 1277;
    int gender = 0;
    int scalePercent = 100;
    int archive = 0;
    int region = -1;
    int dimensions[2]{64,64};
    float fill[4]{0.5f,0.5f,0.5f,1.f};
    bool geometryOnly = false;
    FileField primary, locations;

    bool pair() const { return family == "region" && format != "recipe"; }
    bool group() const { return (family == "sprite" || family == "title") && action != "export"; }
    bool held() const { return action == "new" && family == "model" && primitive == "held"; }
    bool linkedItem() const { return action == "new" && family == "item" && itemFromModel; }
    bool ready() const {
        if (group() && !sprite[0]) return false;
        if ((held() || linkedItem()) && (model < 0 || model >= UINT16_MAX)) return false;
        if (held() && (referenceItem < 0 || referenceItem >= UINT16_MAX || scalePercent < 1 || scalePercent > 1000))
            return false;
        if (linkedItem() && weapon) {
            for (int offset : wearOffsets) if (offset < -128 || offset > 127) return false;
            if (customWear) for (int id : wearModels) if (id < 0 || id >= UINT16_MAX) return false;
        }
        if (family == "region" && action != "export" && (region < 0 || region > UINT16_MAX)) return false;
        if (action == "new" && image(family) && (dimensions[0] < 1 || dimensions[1] < 1)) return false;
        if (action == "import" || action == "export") {
            if (!primary.text[0] || primary.pending) return false;
            if (pair() && (!locations.text[0] || locations.pending)) return false;
        }
        return true;
    }

    Json arguments() const {
        Json args{{"family",family}};
        if (action == "copy" || action == "export") {
            if (sourceDraft && !(family == "region" && action == "copy")) {
                args["source_draft"] = *sourceDraft;
                if (revision) args["revision"] = *revision;
            } else if (family == "binary") {
                args["index"] = source.indexId;
                args["file"] = source.archiveId >= 0 ? source.archiveId : source.fileId;
                if (source.type == T::ArchiveFile) args["member"] = source.fileId;
            } else if (family == "sprite") {
                args["archive"] = source.archiveId == 1 ? "title" : "media";
                args["member"] = source.fileId;
                args["frame"] = std::max(0,source.frameId);
            } else if (family != "title" && family != "region") {
                args["id"] = source.definitionId >= 0 ? source.definitionId : source.fileId;
            }
            if (family == "region") {
                if (action == "copy") args["source"] = static_cast<unsigned>(source.regionId);
                else if (pair()) args["id"] = static_cast<unsigned>(source.regionId);
            }
        }
        if (projectRevision && (action == "copy" || action == "export" || family == "region" || linkedItem() || held()))
            args["project_revision"] = *projectRevision;
        if (family == "region" && action != "export") {
            args["id"] = static_cast<unsigned>(region);
            args["document"] = true;
        }
        if (group()) {
            args[action == "copy" ? "destination_archive" : "archive"] = archive == 1 ? "title" : "media";
            args["name"] = sprite.data();
        }
        if (action == "new") {
            if (held()) {
                args["held_from"] = model;
                args["reference_item"] = referenceItem;
                args["gender"] = gender == 0 ? "male" : "female";
                args["scale_percent"] = scalePercent;
            } else if (family == "model" && !primitive.empty()) args["primitive"] = primitive;
            if (linkedItem()) {
                args["model"] = model;
                if (itemName[0]) args["name"] = itemName.data();
                args["weapon"] = weapon;
                if (weapon) {
                    if (customWear) {
                        args["male_model"] = wearModels[0];
                        args["female_model"] = wearModels[1];
                    }
                    args["male_offset"] = wearOffsets[0];
                    args["female_offset"] = wearOffsets[1];
                }
            }
            if (image(family)) {
                args["width"] = dimensions[0];
                args["height"] = dimensions[1];
                args["fill"] = Json::array();
                for (const auto channel : fill)
                    args["fill"].push_back(static_cast<unsigned>(std::lround(255.f * std::clamp(channel,0.f,1.f))));
            }
        } else if (action == "import") {
            if (pair()) {
                args["terrain"] = primary.text.data();
                args["locations"] = locations.text.data();
            } else args["file"] = primary.text.data();
        } else if (action == "export") {
            args["format"] = format;
            if (format == "obj") args["geometry_only"] = geometryOnly;
        }
        return args;
    }

    void renderFields() {
        const bool importing = action == "import";
        const bool exporting = action == "export";
        if (action == "new" || importing) {
            if (choose("Asset type",family,Families,[&](auto type){ return !importing || importable(type); })) {
                primary = {};
                locations = {};
                error.clear();
            }
        } else {
            ImGui::TextWrapped("%s",source.label.c_str());
            if (sourceDraft && revision) ImGui::TextDisabled("%s · r%llu",sourceDraft->c_str(),
                static_cast<unsigned long long>(*revision));
            else if (source.type == T::Sprite || source.type == T::SpriteFrame)
                ImGui::TextDisabled("Member %d · Frame %d",source.fileId,std::max(0,source.frameId));
            if (action == "copy") {
                const char* note = family == "region" ? "Create an independent map document at an unused region ID." :
                    family == "model" ? "Copy the editable model and its current changes." :
                    family == "title" || family == "sprite" ? "Copy the displayed image into a new sprite group." :
                    "The copy opens independently. Linked assets keep their current IDs.";
                ImGui::TextWrapped("%s",note);
            }
        }
        if (action == "new" && family == "model")
            choose("Start with",primitive,Shapes,[](auto){ return true; });

        if (action == "new" && family == "item")
            ImGui::Checkbox("Start from a committed model",&itemFromModel);
        if (held() || linkedItem()) {
            ImGui::TextUnformatted(held() ? "Source model ID" : "Inventory and ground model ID");
            ImGui::InputInt("##SourceModel",&model);
            if (model < 0 || model >= UINT16_MAX)
                ImGui::TextWrapped("Commit the source model first, then enter its native ID.");
        }
        if (held()) {
            ImGui::TextUnformatted("Reference weapon item ID");
            ImGui::InputInt("##WeaponReference",&referenceItem);
            ImGui::RadioButton("Male",&gender,0);
            ImGui::SameLine();
            ImGui::RadioButton("Female",&gender,1);
            ImGui::TextUnformatted("Size relative to reference (1–1000%)");
            ImGui::InputInt("##WeaponScale",&scalePercent);
            if (referenceItem < 0 || referenceItem >= UINT16_MAX)
                ImGui::TextWrapped("Enter the native item ID of a committed weapon.");
            ImGui::TextWrapped("Match the reference size, position and hand group. Commit this copy, "
                "then use its model ID in the item's held models. Check orientation and grip on the player.");
        }
        if (linkedItem()) {
            ImGui::TextUnformatted("Item name");
            ImGui::InputTextWithHint("##ItemName","Optional · defaults to Item and model ID",itemName.data(),itemName.size());
            ImGui::Checkbox("Right-hand weapon",&weapon);
            if (weapon) {
                if (ImGui::Checkbox("Use separate held models",&customWear) && customWear && wearModels[0] < 0)
                    wearModels[0] = wearModels[1] = model;
                if (customWear) {
                    ImGui::TextUnformatted("Held model IDs (male, female)");
                    ImGui::InputInt2("##HeldModels",wearModels);
                    if (wearModels[0] < 0 || wearModels[0] >= UINT16_MAX ||
                        wearModels[1] < 0 || wearModels[1] >= UINT16_MAX)
                        ImGui::TextWrapped("Enter a committed model ID for each appearance.");
                } else {
                    ImGui::TextWrapped("Both appearances use the inventory model. For a model without "
                        "hand placement or skin groups, first use New → Model → Held weapon from model.");
                }
                ImGui::TextUnformatted("Vertical offsets (male, female)  −128 to 127");
                ImGui::InputInt2("##HeldOffsets",wearOffsets);
            }
            ImGui::TextWrapped("Adjust icon zoom, rotation and offsets in Appearance. "
                "Commit the item to assign its native ID before editing gameplay.");
        }

        if (action == "new" && image(family)) {
            ImGui::TextUnformatted("Width and height in pixels");
            ImGui::InputInt2("##ImageSize",dimensions);
            ImGui::TextUnformatted("Initial color");
            ImGui::ColorEdit4("##InitialColor",fill,ImGuiColorEditFlags_AlphaPreviewHalf);
        }

        if (family == "region" && !exporting) {
            ImGui::TextUnformatted("Destination region ID");
            ImGui::InputInt("##Region", &region,1,256);
            if (region >= 0 && region <= UINT16_MAX)
                ImGui::TextDisabled("Region (%d, %d) · Four planes",region >> 8,region & 255);
            else ImGui::TextDisabled("Choose an unused region from 0 to 65535.");
        }

        if (group()) {
            ImGui::TextUnformatted("New sprite group");
            ImGui::InputTextWithHint("##SpriteGroup","e.g. lantern.dat",sprite.data(),sprite.size());
            ImGui::RadioButton("Media archive",&archive,0);
            ImGui::SameLine();
            ImGui::RadioButton("Title archive",&archive,1);
        }

        if (exporting) {
            const auto enabled = [&](std::string_view choice) {
                if (family == "midi") return choice == "mid";
                if (family == "binary") return choice == "native" || choice == "dump";
                if (choice == "mid" || choice == "dump") return false;
                if (choice == "recipe") return sourceDraft.has_value();
                if (choice == "obj") return family == "model";
                if (choice == "png") return image(family);
                return !image(family);
            };
            if (choose("Format",format,Formats,enabled)) {
                primary = {};
                locations = {};
                error.clear();
            }
            if (format == "obj")
                ImGui::Checkbox("Allow geometry only and drop unsupported attributes",&geometryOnly);
            if (format == "recipe")
                ImGui::TextWrapped("Includes the draft commands and any embedded source files.");
        }
        if (importing || exporting) {
            if (pair()) {
                primary.render("Terrain file","terrain.bin",exporting,error);
                locations.render("Locations file","locations.bin",exporting,error);
            } else {
                const char* hint = importing ? (family == "model" ? "OBJ or GLB" : "PNG, JPEG or WebP") :
                    format == "png" ? "image.png" : format == "obj" ? "model.obj" :
                    format == "recipe" ? "recipe.json" : format == "mid" ? "track.mid" :
                    format == "dump" ? "bytes.txt" : "asset.bin";
                primary.render(importing ? "Source file" : "Output file",hint,exporting,error);
            }
            ImGui::TextWrapped("%s",importing ?
                "Forge stores a snapshot in the project. Each input can be up to 6 MiB." :
                "Choose a new file outside the cache. Existing files are preserved.");
        }
        if (!exporting) {
            ImGui::TextUnformatted("Draft name");
            ImGui::InputTextWithHint("##DraftName","Optional · automatic if blank",draft.data(),draft.size());
        }
    }
};

void CacheExplorer::submitAssetAction(AssetActionDialog& form) {
    if (!authoringHost_) throw std::runtime_error("Start a hosted workspace to use asset actions.");
    const bool exporting = form.action == "export";
    if (exporting) {
        checkExportDestination(form.primary.text.data());
        if (form.pair()) checkExportDestination(form.locations.text.data());
    }
    const auto serial = std::to_string(documentChange_) + "-" + std::to_string(++studioDraftSerial_);
    const auto name = exporting ? form.sourceDraft.value_or("-") :
        form.draft[0] ? std::string(form.draft.data()) : form.family + "-" + serial;
    // All local file I/O is outside the host lock. Only the prepared content
    // travels into the same asset operation used by the headless client.
    auto request = forge::live::prepareAssetAction(form.action,name,form.arguments());
    request["id"] = "editor-asset-" + serial;
    Json result;
    if (!authoringHost_->tryAccess([&](auto& workspace) {
        request["session"] = workspace.localEditorSession();
        result = workspace.run(request);
        if (!result.value("ok",false))
            throw std::runtime_error(result.value("message","Forge rejected this asset action."));
        if (exporting) return;

        const auto created = result.at("draft").get<std::string>();
        pinCurrentDocument();
        cancelModelRequest();
        if (form.family == "model") {
            beginModelRequest(eld::studio::Workspace::Modeling);
            studioRequestedModelDraft_ = created;
            state_.viewportGizmoMode = ViewportGizmoMode::Move;
        } else if (form.family == "region") {
            // The tree belongs to the pinned project snapshot. A new region
            // only has a catalog row once the next view has been installed.
            pendingAssetRegion_ = {static_cast<std::uint16_t>(form.region),workspace.projectRevision()};
        } else {
            if (workspace.definitionRevision(created)) {
                state_.selection = bindDefinitionDraft(created,workspace.definitionInspection(created));
                if (form.action == "new" && (form.family == "npc" || form.family == "location"))
                    newDefinitionModelPrompt_ = state_.selection.key;
            } else selectAuxiliaryDraft(workspace,created,result.at("target"));
            explorerInspectorOpen_ = true;
            pinCurrentDocument();
        }
    })) throw std::runtime_error("Forge is busy. Retry the operation.");

    if (exporting) {
        forge::live::writeAssetExport(result,form.primary.text.data(),
            form.pair() ? form.locations.text.data() : "");
        cacheReloadStatus_ = form.pair() ? "Exported terrain and locations" : "Exported " +
            std::filesystem::path(form.primary.text.data()).filename().string();
    } else cacheReloadStatus_.clear();
}

void CacheExplorer::renderAssetActions() {
    if (pendingAssetRegion_ && projectRevision_ && *projectRevision_ >= pendingAssetRegion_->second) {
        const auto id = pendingAssetRegion_->first;
        pendingAssetRegion_.reset();
        if (const auto* node = assetnav::find(state_.rootNode,{assetnav::K::Region,id})) {
            state_.selection = assetnav::selection(*node);
            editableRegionDocuments_.insert(state_.selection.key);
            pinCurrentDocument();
        } else cacheReloadStatus_ = "Region " + std::to_string(id) +
            " is in the world draft. Resolve project preview errors to view it.";
    }

    const auto& selection = state_.selection;
    auto family = selectedFamily(selection);
    if (const auto it = auxiliaryDocuments_.find(selection.key); it != auxiliaryDocuments_.end())
        family = forge::live::assetFamily(it->second.target);
    const auto source = documentDraftName(selection);
    const auto* capability = forge::assetCapability(family);
    const bool supported = !family.empty() && (source || family == "title" ||
        selection.definitionId >= 0 || selection.fileId >= 0 || selection.regionId >= 0 ||
        (family == "binary" && selection.archiveId >= 0));
    const bool canCopy = supported && capability && capability->copy;
    const auto open = [&](std::string action) {
        detachFollow();
        assetAction_ = std::make_shared<AssetActionDialog>();
        auto& form = *assetAction_;
        form.action = action;
        form.family = family;
        form.source = selection;
        form.projectRevision = projectRevision_;
        form.archive = selection.archiveId == 1 ? 1 : 0;
        if (action == "new" || action == "import") {
            if (family == "title") form.family = "sprite";
            if ((!capability || (!capability->create && family != "title")) || (action == "import" && !importable(form.family)))
                form.family = "model";
            if (action == "new" && family == "model") {
                if (!source) form.model = selection.fileId;
                else if (authoringHost_) {
                    authoringHost_->tryAccess([&](auto& workspace) {
                        for (const auto& published : workspace.publishedAssets()) {
                            if (published.name != *source) continue;
                            if (const auto* stored = std::get_if<forge::StoredModel>(&published.identity))
                                form.model = stored->id;
                        }
                    });
                }
                form.itemFromModel = form.model >= 0;
            }
        } else {
            form.sourceDraft = source;
            if (isModelDraft(selection)) form.revision = state_.studioModelRevision;
            else if (const auto it = auxiliaryDocuments_.find(selection.key); it != auxiliaryDocuments_.end())
                form.revision = it->second.revision;
            else if (const auto it = sharedDefinitions_.find(selection.key); it != sharedDefinitions_.end())
                form.revision = it->second.revision;
            else if (family == "region" && action == "export" && sharedRenderedRegion_ == selection.regionId) {
                form.sourceDraft = sharedDraft_;
                form.revision = sharedRevision_;
            }
        }
        if (action == "export")
            form.format = family == "model" ? "obj" : family == "midi" ? "mid" : image(family) ? "png" : "native";
        ImGui::OpenPopup("###AssetAction");
    };
    if (ImGui::Button("New…",ImVec2(0,24))) open("new");
    if (family == "model") {
        ImGui::SameLine();
        if (ImGui::Button("Create item…",ImVec2(0,24))) {
            open("new");
            assetAction_->family = "item";
            assetAction_->itemFromModel = true;
            assetAction_->weapon = true;
        }
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(!canCopy || pendingDefinitionTransaction_);
    if (ImGui::Button("Copy…",ImVec2(0,24))) open("copy");
    if (!canCopy && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("%s",capability && !capability->limitation.empty() ? capability->limitation.data() :
                          "Select a model, image, editable definition, frame set or region first.");
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Import…",ImVec2(0,24))) open("import");
    ImGui::SameLine();
    ImGui::BeginDisabled(!supported || pendingDefinitionTransaction_);
    if (ImGui::Button("Export…",ImVec2(0,24))) open("export");
    if (!supported && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("Select an asset to export its working content.");
    ImGui::EndDisabled();

    if (!assetAction_) return;
    auto& form = *assetAction_;
    const auto label = form.action == "new" ? "Create" : form.action == "import" ? "Import" :
        form.action == "copy" ? "Copy" : "Export";
    const std::string title = std::string(label) + " asset###AssetAction";
    const auto* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->GetCenter(),ImGuiCond_Appearing,ImVec2(.5f,.5f));
    ImGui::SetNextWindowSizeConstraints({std::min(470.f,viewport->WorkSize.x-24.f),0},
        {std::min(470.f,viewport->WorkSize.x-24.f),viewport->WorkSize.y-24.f});
    bool visible = true;
    if (!ImGui::BeginPopupModal(title.c_str(),&visible,ImGuiWindowFlags_AlwaysAutoResize)) {
        assetAction_.reset();
        return;
    }
    ImGui::PushItemWidth(-1.f);
    form.renderFields();
    ImGui::PopItemWidth();
    if (!form.error.empty()) ImGui::TextWrapped("%s",form.error.c_str());
    ImGui::Separator();
    bool close = !visible || ImGui::IsKeyPressed(ImGuiKey_Escape);
    ImGui::BeginDisabled(!form.ready());
    if (ImGui::Button(label,ImVec2(106,0))) {
        try {
            submitAssetAction(form);
            close = true;
        } catch (const std::exception& error) {
            form.error = error.what();
        }
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Cancel")) close = true;
    if (close) {
        ImGui::CloseCurrentPopup();
        assetAction_.reset();
    }
    ImGui::EndPopup();
}

} // namespace eld::elforge
