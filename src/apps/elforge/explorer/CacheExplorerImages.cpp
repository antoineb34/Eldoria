#include "explorer/CacheExplorer.h"
#include "explorer/AssetNavigation.h"
#include "ui/PropertyTable.h"
#include "command/CommandReader.h"
#include "command/CommandWriter.h"
#include "live/DocumentIdentity.h"
#include "publication/PublicationPlan.h"
#include "publication/CompileOptions.h"
#include "command/StagedInput.h"
#include "live/AssetActions.h"
#include "live/LiveWorkspace.h"
#include "image/IndexedImageEncoder.h"
#include "image/PngWriter.h"
#include "animation/FrameEncoder.h"
#include <nlohmann/json.hpp>
#include <imgui.h>
#include <algorithm>
#include <cmath>
#include <numeric>

namespace eld::elforge {
using namespace eld::forge;
using Json = nlohmann::json;
namespace {
using T = CacheTreeNodeType;
Json encoded(const CommandTarget& target, std::vector<Command> commands={}) {
    return Json::parse(CommandWriter{}.write({target,std::move(commands)}));
}
void requireOk(const Json& result) {
    if (!result.value("ok",false)) throw std::runtime_error(result.value("message","Forge rejected the operation"));
}
std::string transaction(live::Workspace& workspace,const char* prefix) {
    return std::string(prefix)+"-"+std::to_string(workspace.status().at("change").get<std::uint64_t>());
}
graphics::RgbaImage previewPixels(const ImageSession& image, int mode, const ImageCanvas& canvas) {
    const auto options=readImageOptions(canvas.options());
    if (mode==8) {
        const auto compiled=image.compile(options);
        return graphics::ImageBuilder{}.build(compiled.image,graphics::ImageBounds::Frame,image.activeFrame());
    }
    return image.preview({static_cast<PreviewKind>(mode)},options).pixels;
}
}

std::optional<CommandTarget> CacheExplorer::auxiliaryTarget(const CacheSelection& selection) const {
    if (selection.fileId<0 || selection.fileId>65535 || selection.frameId>65535) return std::nullopt;
    const auto id=static_cast<std::uint16_t>(selection.fileId);
    if (selection.type==T::Animation) return eld::forge::animation::FrameTarget{id};
    if (selection.type==T::Texture) return ImageTarget{TextureTarget{id}};
    if (selection.type==T::Sprite || selection.type==T::SpriteFrame)
        return ImageTarget{SpriteTarget{selection.archiveId==1?assets::image::SpriteArchive::Title:
            assets::image::SpriteArchive::Media,id,static_cast<std::uint16_t>(std::max(0,selection.frameId))}};
    return std::nullopt; // The title JPEG has no native write destination.
}

void CacheExplorer::selectAuxiliaryDraft(live::Workspace& workspace, const std::string& name, const Json& target) {
    // Status deliberately omits imported bytes. Bind the immutable input from
    // the active session instead of reconstructing a recipe from the summary.
    if (target.at("type") != "frame_set") {
        selectAuxiliaryDraft(name,workspace.imageInspection(name).target());
        return;
    }
    const auto recipe = resolvePublicationRecipe(
        Json{{"format","eldoria.forge"},{"version",1},{"target",target},{"commands",Json::array()}},
        workspace.publishedAssets());
    selectAuxiliaryDraft(name,CommandReader{}.read(recipe.dump()).target);
}

void CacheExplorer::selectAuxiliaryDraft(const std::string& name,const CommandTarget& target) {
    for (const auto& [key,doc]:auxiliaryDocuments_) if (doc.name==name) {
        state_.selection=doc.selection;
        return;
    }
    CacheSelection selection;
    // Reuse a native document when the source has a catalog identity. Prefer
    // the current selection so a frame-zero sprite does not create two tabs.
    if (const auto native=live::nativeDocumentKey(target)) {
        const auto matches=[&](const CacheSelection& candidate) {
            const auto source=auxiliaryTarget(candidate);
            return source && live::nativeDocumentKey(*source)==native;
        };
        if (matches(state_.selection))
            selection=state_.selection;
        else {
            const auto search=[&](const auto& self,const CacheTreeNode& node)->const CacheTreeNode* {
                if (matches(assetnav::selection(node))) return &node;
                for (const auto& child:node.children) if (const auto* found=self(self,child)) return found;
                return nullptr;
            };
            if (const auto* node=search(search,state_.rootNode)) selection=assetnav::selection(*node);
        }
    }
    // New assets and historical drafts can lack an active native selection.
    if (selection.key.empty() || auxiliaryDocuments_.contains(selection.key)) {
        selection={};
        selection.key="forge/shared-asset/"+name;
        selection.label=name;
        selection.type=std::holds_alternative<eld::forge::animation::FrameTarget>(target)?T::Animation:T::Texture;
        if (const auto* image=std::get_if<ImageTarget>(&target)) {
            if (std::holds_alternative<SpriteTarget>(*image)) selection.type=T::SpriteFrame;
            const auto isSprite = [](const auto* value) {
                return value && std::holds_alternative<NewSprite>(value->destination);
            };
            if (isSprite(std::get_if<BlankImage>(image)) || isSprite(std::get_if<ImportedImage>(image)))
                selection.type=T::SpriteFrame;
            if (std::holds_alternative<TitleBackground>(*image)) selection.type=T::Image;
        }
    }
    AuxiliaryDocument doc;
    doc.name=name; doc.target=target; doc.selection=selection;
    auxiliaryDocuments_.emplace(selection.key,std::move(doc));
    state_.selection=selection;
}

void CacheExplorer::renderAuxiliaryDraftMenu(live::Workspace& workspace) {
    const auto status=workspace.status();
    for (const char* label:{"Images","Frame sets"}) if (ImGui::BeginMenu(label)) {
        const bool frames=std::string_view(label)=="Frame sets";
        for (const auto& [name,summary]:status.at("drafts").items()) {
            if (summary.value("delivered",false)) continue;
            const auto type=summary.at("target").at("type").get<std::string>();
            if (frames ? type!="frame_set" : (type!="texture" && type!="sprite" && type!="new" && type!="import" && type!="title")) continue;
            if (ImGui::MenuItem(name.c_str())) {
                selectAuxiliaryDraft(workspace,name,summary.at("target"));
                pinCurrentDocument();
            }
        }
        ImGui::EndMenu();
    }
}

void CacheExplorer::prepareAuxiliaryDocument() {
    state_.displayedSpriteFrame.reset();
    // Keep the viewport live even with Binary open or the inspector folded.
    if (state_.selection.type == T::Sequence) {
        const auto* snapshot = explorerDefinitionSnapshot();
        const auto* definition = snapshot ? std::get_if<sequence::SequenceDefinition>(&snapshot->draft())
                                          : (state_.activeSequence ? &*state_.activeSequence : nullptr);
        if (definition) {
            if (authoringHost_ && !animationOptions_.frameDraft.empty())
                authoringHost_->tryAccess([&](auto& workspace) { prepareSequencePreview(*definition, &workspace); });
            else
                prepareSequencePreview(*definition, nullptr);
        }
    }
    if (!authoringHost_) return;
    const auto key=state_.selection.key;
    auto found=auxiliaryDocuments_.find(key);
    if (key!=auxiliaryPreviewKey_ || (pixelGesture_ && pixelGesture_->lastFrame+1!=ImGui::GetFrameCount())) {
        pixelGesture_.reset();
        canvasPixels_.reset();
        canvasMasks_.clear();
    }
    if (imageSourceSession_ && (found!=auxiliaryDocuments_.end() || key!=imageSource_.selection.key ||
            projectRevision_!=imageSource_.previewRevision)) {
        imageSourceSession_.reset();
        imageSource_={};
    }
    if (frameSourceSession_ && (found!=auxiliaryDocuments_.end() || key!=frameSource_.selection.key ||
            projectRevision_!=frameSource_.previewRevision)) {
        frameSourceSession_.reset();
        frameSource_={};
    }
    frameSource_.fresh=false;
    // Reopen a saved or agent-authored working copy when visiting its source.
    if (found==auxiliaryDocuments_.end()) {
        const auto source=auxiliaryTarget(state_.selection);
        if (!source) return;
        try {
            authoringHost_->tryAccess([&](auto& workspace) {
                const auto name=workspace.editorDocument(*source);
                if (!name) {
                    if (workspace.projectRevision()!=projectRevision_) return;
                    if (const auto* frames=std::get_if<eld::forge::animation::FrameTarget>(&*source)) {
                        auto& doc=frameSource_;
                        if (!frameSourceSession_) {
                            frameSourceSession_=std::make_unique<eld::forge::animation::FrameSession>(projectAssets().frames,*frames);
                            doc.selection=state_.selection;
                            doc.target=*source;
                            doc.previewRevision=*projectRevision_;
                            doc.modelId=animationOptions_.modelId;
                        }
                        doc.fresh=auxiliaryPreviewKey_==key && auxiliaryPreviewRevision_==doc.previewRevision;
                        if (!doc.fresh || auxiliaryPreviewModel_!=doc.modelId)
                            prepareFramePreview(doc,frameSourceSession_->draft());
                        auxiliaryPreviewKey_=key;
                        auxiliaryPreviewRevision_=doc.previewRevision;
                        auxiliaryPreviewMode_=doc.previewMode;
                        auxiliaryPreviewModel_=doc.modelId;
                        return;
                    }
                    const auto* target=std::get_if<ImageTarget>(&*source);
                    if (!target) return;
                    if (!imageSourceSession_) {
                        imageSourceSession_=std::make_unique<ImageSession>(projectAssets().cache(),*target);
                        imageSource_.selection=state_.selection;
                        imageSource_.target=*source;
                        imageSource_.previewRevision=*projectRevision_;
                    }
                    auto& doc=imageSource_;
                    doc.fresh=auxiliaryPreviewKey_==key && auxiliaryPreviewRevision_==doc.previewRevision;
                    if (!doc.fresh) {
                        const auto& pixels=imageSourceSession_->draft();
                        if (state_.selection.type==T::Texture) state_.activeTexture=projectTextures().create(pixels);
                        else state_.activeSpritePreview=pixels;
                    }
                    prepareImageCanvas(doc,*imageSourceSession_);
                    auxiliaryPreviewKey_=key;
                    auxiliaryPreviewRevision_=doc.previewRevision;
                    auxiliaryPreviewMode_=doc.previewMode;
                    return;
                }
                // A frame-zero sprite and its parent can address the same document.
                if (const auto existing=std::find_if(auxiliaryDocuments_.begin(),auxiliaryDocuments_.end(),
                        [&](const auto& pair){return pair.second.name==*name;}); existing!=auxiliaryDocuments_.end()) {
                    state_.selection=existing->second.selection;
                    return;
                }
                auxiliaryPreviewRevision_=UINT64_MAX;
                AuxiliaryDocument doc;
                doc.name=*name; doc.target=*source; doc.selection=state_.selection;
                if (frameSourceSession_) doc.modelId=frameSource_.modelId;
                auxiliaryDocuments_.emplace(key,std::move(doc));
            });
        } catch (const std::exception& error) { cacheReloadStatus_=error.what(); }
        found=auxiliaryDocuments_.find(key);
    }
    if (found==auxiliaryDocuments_.end()) return;
    auto& doc=found->second;
    doc.fresh=false;
    bool missing=false;
    try {
        authoringHost_->tryAccess([&](auto& workspace) {
            const auto revision=workspace.documentRevision(doc.name);
            if (!revision || (revision->delivered && live::nativeDocumentKey(doc.target))) {
                missing=true;
                return;
            }
            // Input collected before this refresh belongs to the displayed revision.
            const bool displayed=auxiliaryPreviewKey_==key && doc.revision==revision->revision &&
                auxiliaryPreviewRevision_==revision->previewRevision && auxiliaryPreviewMode_==doc.previewMode;
            doc.revision=revision->revision; doc.previewRevision=revision->previewRevision;
            doc.delivered=revision->delivered; doc.canUndo=revision->canUndo; doc.canRedo=revision->canRedo;
            if (auxiliaryPreviewKey_!=key || auxiliaryPreviewRevision_!=doc.previewRevision ||
                auxiliaryPreviewMode_!=doc.previewMode || auxiliaryPreviewModel_!=doc.modelId) {
                if (std::holds_alternative<ImageTarget>(doc.target)) {
                    const auto& image=workspace.imageInspection(doc.name);
                    graphics::RgbaImage pixels;
                    try { pixels=previewPixels(image,doc.previewMode,doc.canvas); }
                    catch (const std::exception& error) {
                        doc.status=error.what(); doc.previewMode=1;
                        pixels=image.draft();
                    }
                    state_.activeTexture.reset(); state_.activeSpritePreview.reset(); state_.activeImage.reset();
                    if (state_.selection.type==T::Texture) state_.activeTexture=projectTextures().create(pixels);
                    else if (state_.selection.type==T::Sprite || state_.selection.type==T::SpriteFrame) state_.activeSpritePreview=pixels;
                    else state_.activeImage=pixels;
                } else {
                    prepareFramePreview(doc,workspace.frameInspection(doc.name).draft());
                }
            }
            doc.fresh=displayed;
            if (std::holds_alternative<ImageTarget>(doc.target)) {
                const auto& image=workspace.imageInspection(doc.name);
                if (doc.selection.type==T::Sprite || doc.selection.type==T::SpriteFrame)
                    state_.displayedSpriteFrame=image.activeFrame();
                if (doc.previewMode==1 && !doc.delivered) prepareImageCanvas(doc,image);
            }
            auxiliaryPreviewKey_=key; auxiliaryPreviewRevision_=doc.previewRevision;
            auxiliaryPreviewMode_=doc.previewMode; auxiliaryPreviewModel_=doc.modelId;
        });
    } catch (const std::exception& error) { doc.status=error.what(); }
    if (missing) {
        auxiliaryDocuments_.erase(found);
        auxiliaryPreviewRevision_=UINT64_MAX;
        handleSelectionChanged();
    }
}

void CacheExplorer::applyAuxiliaryCommands(live::Workspace& workspace,AuxiliaryDocument& doc,std::vector<Command> commands) {
    if (!doc.fresh || doc.delivered) return;
    try {
        const auto edits=Json::parse(CommandWriter{}.writeCommands({doc.target,std::move(commands)}));
        if (doc.name.empty()) {
            const bool image=&doc==&imageSource_ && imageSourceSession_;
            const bool frames=&doc==&frameSource_ && frameSourceSession_;
            if ((!image && !frames) || workspace.projectRevision()!=doc.previewRevision ||
                    workspace.editorDocument(doc.target))
                throw std::runtime_error("Asset changed. Review the current version before editing.");
            // Only an accepted first edit should open a document.
            const auto name=transaction(workspace,frames?"frames":"image");
            const auto opened=workspace.run({{"op","open"},{"session",workspace.localEditorSession()},
                {"draft",name},{"id","open-"+name},{"target",encoded(doc.target).at("target")},
                {"shared",true},{"document",true},{"commands",edits},{"project_revision",doc.previewRevision}});
            requireOk(opened);
            doc.fresh=false;
            auto& next=auxiliaryDocuments_.emplace(doc.selection.key,doc).first->second;
            next.name=opened.at("draft").get<std::string>();
            next.revision=opened.at("revision").get<std::uint64_t>();
            next.previewRevision=opened.at("preview_revision").get<std::uint64_t>();
            auxiliaryPreviewRevision_=UINT64_MAX;
            pinCurrentDocument();
            return;
        }
        const auto current=workspace.documentRevision(doc.name);
        if (!current || current->revision!=doc.revision || current->previewRevision!=doc.previewRevision)
            throw std::runtime_error("Draft changed. Review the new revision before editing.");
        requireOk(workspace.run({{"op","apply"},{"session",workspace.localEditorSession()},
            {"draft",doc.name},{"revision",doc.revision},{"id",transaction(workspace,"edit-asset")},
            {"commands",edits}}));
        pinCurrentDocument();
        doc.fresh=false; // No second edit from an old snapshot in the same frame.
        doc.status="Working copy updated";
    } catch (const std::exception& error) { doc.status=error.what(); }
}

void CacheExplorer::auxiliaryHistory(live::Workspace& workspace,AuxiliaryDocument& doc,const char* op) {
    if (!doc.fresh || doc.delivered) return;
    try {
        requireOk(workspace.run({{"op",op},{"session",workspace.localEditorSession()},
            {"draft",doc.name},{"revision",doc.revision},{"id",transaction(workspace,op)}}));
        pinCurrentDocument();
        doc.fresh=false;
        doc.status="History updated";
    } catch (const std::exception& error) { doc.status=error.what(); }
}

namespace {
void updateConversion(ImageCanvas& canvas,const ImageSession& image,std::uint64_t revision) {
    auto& conversion=canvas.conversion;
    if (conversion.revision!=revision) {
        conversion={};
        conversion.revision=revision;
        try {
            auto result=image.compile(readImageOptions(canvas.options()));
            conversion.original=result.originalColours;
            conversion.resulting=result.resultingColours;
            conversion.quantized=result.quantized;
            conversion.maxError=result.maxColourError;
            conversion.transparency=result.transparencyChanges;
            conversion.palette=std::move(result.image.palette);
            conversion.warnings=std::move(result.warnings);
            for (const auto& layout:result.layoutChanges) conversion.warnings.push_back("Layout change · "+layout);
        } catch (const std::exception& error) { conversion.error=error.what(); }
    }
}
}

bool CacheExplorer::renderAuxiliaryInspector() {
    auto found=auxiliaryDocuments_.find(state_.selection.key);
    if (found==auxiliaryDocuments_.end()) {
        const auto target=auxiliaryTarget(state_.selection);
        if (target && authoringHost_) {
            if (std::holds_alternative<ImageTarget>(*target)) {
                if (imageSourceSession_ && imageSource_.selection.key==state_.selection.key) {
                    ImGui::TextUnformatted(state_.selection.label.c_str());
                    ImGui::TextDisabled("First change starts a draft");
                    if (!authoringHost_->tryAccess([&](auto& workspace) {
                        renderImageDocument(workspace,imageSource_);
                    })) ImGui::TextDisabled("Forge busy");
                    if (!imageSource_.status.empty()) ImGui::TextWrapped("%s",imageSource_.status.c_str());
                    ImGui::Separator();
                }
            } else if (frameSourceSession_ && frameSource_.selection.key==state_.selection.key) {
                ImGui::TextUnformatted(state_.selection.label.c_str());
                ImGui::TextDisabled("First change starts a draft");
                if (!authoringHost_->tryAccess([&](auto& workspace) {
                    renderFrameDocument(workspace,frameSource_);
                })) ImGui::TextDisabled("Forge busy");
                if (!frameSource_.status.empty()) ImGui::TextWrapped("%s",frameSource_.status.c_str());
                ImGui::Separator();
            }
        }
        return false;
    }
    auto& doc=found->second;
    ImGui::TextUnformatted(state_.selection.label.c_str());
    ImGui::TextDisabled("%s",doc.delivered?"Committed":documentDraftStatus(doc.name));
    if (!authoringHost_) return true;
    try {
        if (!authoringHost_->tryAccess([&](auto& workspace) {
            const auto revision=workspace.documentRevision(doc.name);
            if (!revision) return;
            // Respect the revision actually presented in the viewport.
            if (revision->revision!=doc.revision || revision->previewRevision!=doc.previewRevision)
                doc.fresh=false;
            ImGui::BeginDisabled(!doc.fresh || doc.delivered || !doc.canUndo);
            if (ImGui::Button("Undo")) auxiliaryHistory(workspace,doc,"undo");
            ImGui::EndDisabled(); ImGui::SameLine();
            ImGui::BeginDisabled(!doc.fresh || doc.delivered || !doc.canRedo);
            if (ImGui::Button("Redo")) auxiliaryHistory(workspace,doc,"redo");
            ImGui::EndDisabled();
            ImGui::SameLine();
            const auto status=workspace.status();
            const bool owned=status.at("drafts").contains(doc.name) &&
                status.at("drafts").at(doc.name).at("owner")==status.at("local_editor");
            if (doc.fresh && std::holds_alternative<ImageTarget>(doc.target))
                updateConversion(doc.canvas,workspace.imageInspection(doc.name),doc.previewRevision);
            const auto options=doc.canvas.options();
            const bool blocked=doc.canvas.conversion.revision==doc.previewRevision &&
                !doc.canvas.conversion.error.empty();
            if (renderAssetCommit(workspace,doc.name,doc.revision,doc.fresh && !doc.delivered && owned,
                    doc.status,&options,!blocked)) {
                doc.delivered=true; doc.fresh=false;
                return;
            }
            // Fetch the live session only after operations that may replace it.
            if (std::holds_alternative<ImageTarget>(doc.target)) renderImageDocument(workspace,doc);
            else renderFrameDocument(workspace,doc);
        })) ImGui::TextDisabled("Forge busy");
    } catch (const std::exception& error) { doc.status=error.what(); }
    if (!doc.status.empty()) ImGui::TextWrapped("%s",doc.status.c_str());
    return true;
}

namespace {
void renderConversion(ImageCanvas& canvas,const ImageSession& image,std::uint64_t revision,bool editable) {
    updateConversion(canvas,image,revision);
    const auto& conversion=canvas.conversion;
    if (!conversion.error.empty()) {
        ImGui::TextWrapped("Native conversion blocked. %s",conversion.error.c_str());
        return;
    }
    ImGui::Text("%zu colours  /  %zu native",conversion.original,conversion.resulting);
    if (conversion.quantized) ImGui::Text("Max colour error %.2f",conversion.maxError);
    if (conversion.transparency) ImGui::Text("Transparency changes %zu",conversion.transparency);
    for (const auto& warning:conversion.warnings) ImGui::TextWrapped("%s",warning.c_str());
    ImGui::TextDisabled("Native palette · click to sample");
    const int columns=std::max(1,int(ImGui::GetContentRegionAvail().x/(16.f+ImGui::GetStyle().ItemSpacing.x)));
    ImGui::BeginDisabled(!editable);
    for (int i=0;i<static_cast<int>(conversion.palette.size());++i) {
        if (i%columns) ImGui::SameLine();
        const auto rgb=conversion.palette[i];
        const ImVec4 swatch{((rgb>>16)&255)/255.f,((rgb>>8)&255)/255.f,(rgb&255)/255.f,i?1.f:0.f};
        ImGui::PushID(i);
        if (ImGui::ColorButton("##IndexedColour",swatch,ImGuiColorEditFlags_NoDragDrop,{16,16}))
            canvas.fill={swatch.x,swatch.y,swatch.z,swatch.w};
        ImGui::PopID();
    }
    ImGui::EndDisabled();
}

void renderSpriteFrames(ImageCanvas& canvas, const ImageSession& image, std::vector<Command>& edits) {
    const auto active=image.activeFrame();
    const auto count=static_cast<std::uint32_t>(image.previewFrameCount());
    ImGui::Text("Editing %u of %u",unsigned(active)+1,count);
    if (image.fixedFrameCount())
        ImGui::TextWrapped("Published slots stay fixed. Open other native frames in Explorer. Appended frames can move.");
    ImGui::BeginDisabled(count>=65536);
    if (ImGui::Button("Duplicate and edit")) {
        edits.push_back(ImageCommand{ImageOperation{DuplicateFrame{}}});
        edits.push_back(ImageCommand{ImageOperation{SelectSpriteFrame{static_cast<std::uint16_t>(count),count+1}}});
    }
    ImGui::EndDisabled();
    if (count<2) return;
    canvas.frameChoice=std::clamp(canvas.frameChoice,0,int(count)-1);
    int position=canvas.frameChoice+1;
    if (ImGui::SliderInt("Frame",&position,1,int(count),"%d",ImGuiSliderFlags_AlwaysClamp))
        canvas.frameChoice=position-1;
    ImGui::BeginDisabled(canvas.frameChoice==active || !image.editableFrame(canvas.frameChoice));
    if (ImGui::Button("Edit frame"))
        edits.push_back(ImageCommand{ImageOperation{SelectSpriteFrame{static_cast<std::uint16_t>(canvas.frameChoice),count}}});
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(canvas.frameChoice==active || canvas.frameChoice<int(image.fixedFrameCount()) ||
        active<image.fixedFrameCount());
    if (ImGui::Button("Move here")) {
        std::vector<std::uint16_t> order(count);
        std::iota(order.begin(),order.end(),0);
        order.erase(order.begin()+active);
        order.insert(order.begin()+canvas.frameChoice,active);
        edits.push_back(ImageCommand{ImageOperation{ReorderFrames{std::move(order)}}});
        edits.push_back(ImageCommand{ImageOperation{SelectSpriteFrame{static_cast<std::uint16_t>(canvas.frameChoice),count}}});
    }
    ImGui::EndDisabled();
}
}

void CacheExplorer::renderImageDocument(live::Workspace& workspace,AuxiliaryDocument& doc) {
    const bool source=doc.name.empty();
    const auto& session=source?*imageSourceSession_:workspace.imageInspection(doc.name);
    auto& canvas=doc.canvas;
    const auto width=session.draft().width, height=session.draft().height;
    const bool sprite=state_.selection.type==T::Sprite || state_.selection.type==T::SpriteFrame;
    const auto permission=documentSaveStates_.find(doc.name);
    const bool editable=doc.fresh && !doc.delivered && !followingAgent() &&
        (source || (permission!=documentSaveStates_.end() && permission->second.owned));
    ImGui::Separator();
    if (source) ImGui::Text("%u × %u pixels",width,height);
    else {
        ui::PropertyTable properties("ImageProperties");
        const auto label="Frame "+std::to_string(session.activeFrame());
        const auto widthLinks=hexInspector_.draftFieldLinks(label+" width",doc.previewRevision);
        const auto heightLinks=hexInspector_.draftFieldLinks(label+" height",doc.previewRevision);
        if (ui::PropertyTable::matches("Width")) properties.editRow("Width",0,[&]{ImGui::Text("%u",width);},&widthLinks);
        if (ui::PropertyTable::matches("Height")) properties.editRow("Height",0,[&]{ImGui::Text("%u",height);},&heightLinks);
    }
    if (!source) {
        const char* modes[]={"Original","Modified","Side by side","Difference","Enlarged","Palette","Tiled","Sprite sheet","Native result"};
        ImGui::SetNextItemWidth(-1);
        if (ImGui::BeginCombo("##ImagePreview",modes[doc.previewMode])) {
            for (int i=0;i<IM_ARRAYSIZE(modes);++i) {
                if (!sprite && i==7) continue;
                if (ImGui::Selectable(modes[i],i==doc.previewMode)) doc.previewMode=i;
            }
            ImGui::EndCombo();
        }
        if (doc.previewMode!=1 && ImGui::Button("Return to painting",ImVec2{-1.f,0.f})) doc.previewMode=1;
    }
    std::vector<Command> edits;
    const auto operation=[&](ImageOperation op){edits.push_back(ImageCommand{std::move(op)});};
    const bool masked=session.selections().contains(canvas.mask);
    ImGui::BeginDisabled(!editable || doc.previewMode!=1);
    if (ImGui::CollapsingHeader("Paint",ImGuiTreeNodeFlags_DefaultOpen)) {
        static constexpr const char* tools[]={"Pencil","Eraser","Bucket","Pick","Box mask","Wand"};
        const float buttonWidth=std::max(1.f,(ImGui::GetContentRegionAvail().x-2*ImGui::GetStyle().ItemSpacing.x)/3);
        for (int i=0;i<IM_ARRAYSIZE(tools);++i) {
            if (i%3) ImGui::SameLine();
            const bool active=i==canvas.tool;
            if (active) ImGui::PushStyleColor(ImGuiCol_Button,ImGui::GetStyleColorVec4(ImGuiCol_HeaderActive));
            if (ImGui::Button(tools[i],{buttonWidth,0})) canvas.tool=i;
            if (active) ImGui::PopStyleColor();
        }
        ImGui::SetNextItemWidth(-1);
        ImGui::ColorEdit4("##PaintColour",canvas.fill.data(),ImGuiColorEditFlags_AlphaBar);
        if (canvas.tool==ImageCanvas::Bucket || canvas.tool==ImageCanvas::Wand)
            ImGui::SliderInt("Tolerance",&canvas.tolerance,0,255,"%d",ImGuiSliderFlags_AlwaysClamp);
        if (canvas.tool==ImageCanvas::Pencil || canvas.tool==ImageCanvas::Eraser)
            ImGui::SliderInt("Radius",&canvas.radius,0,MaxStrokeRadius,"%d px",ImGuiSliderFlags_AlwaysClamp);
        if (ImGui::SmallButton("Fit")) canvas.zoom=canvas.panX=canvas.panY=0;
        ImGui::SameLine();
        if (ImGui::SmallButton("1:1")) {canvas.zoom=1; canvas.panX=canvas.panY=0;}
        ImGui::SameLine();
        ImGui::Checkbox("Grid",&canvas.grid);
        ImGui::TextWrapped("Wheel to zoom, middle drag to pan. Right-click samples a pixel. Esc cancels a stroke.");
        if (ImGui::BeginCombo("Mask",masked?canvas.mask.c_str():"Whole image")) {
            if (ImGui::Selectable("Whole image",!masked)) canvas.mask="all";
            for (const auto& [name,selection]:session.selections())
                if (ImGui::Selectable(name.c_str(),canvas.mask==name)) canvas.mask=name;
            ImGui::EndCombo();
        }
        if (const auto mask=session.selections().find(canvas.mask);mask!=session.selections().end()) {
            ImGui::Text("%zu selected",mask->second.count);
            ImGui::Checkbox("Shade outside",&canvas.showMask);
            if (ImGui::Button("Clear outside mask")) operation(ApplyMask{canvas.mask});
        }
        if (ImGui::Button(canvas.mask=="all"?"Fill all":"Fill mask")) operation(Fill{canvas.mask,canvas.colour()});
        ImGui::SliderFloat("Brightness",&canvas.brightness,-1,1);
        if (ImGui::Button("Apply brightness")) operation(Brightness{canvas.mask,canvas.brightness});
    }
    if (sprite && ImGui::CollapsingHeader("Sprite frames",ImGuiTreeNodeFlags_DefaultOpen))
        renderSpriteFrames(canvas,session,edits);
    if (ImGui::CollapsingHeader("Transform and crop")) {
        if (ImGui::Button("Rotate 90°")) operation(Rotate{1});
        if (ImGui::Button("Flip horizontal")) operation(FlipHorizontal{});
        ImGui::SameLine();
        if (ImGui::Button("Flip vertical")) operation(FlipVertical{});
        ImGui::InputInt2("Width / height",canvas.dimensions.data());
        ImGui::Checkbox("Bilinear",&canvas.bilinear);
        ImGui::BeginDisabled(canvas.dimensions[0]<=0 || canvas.dimensions[1]<=0 ||
            canvas.dimensions[0]>65535 || canvas.dimensions[1]>65535);
        if (ImGui::Button("Resize")) operation(Resize{static_cast<std::uint32_t>(canvas.dimensions[0]),
            static_cast<std::uint32_t>(canvas.dimensions[1]),canvas.bilinear?ResizeFilter::Bilinear:ResizeFilter::Nearest});
        ImGui::EndDisabled();
        ImGui::TextUnformatted("X / Y / width / height");
        ImGui::SetNextItemWidth(-1);
        ImGui::InputInt4("##Rectangle",canvas.rectangle.data());
        const auto& r=canvas.rectangle;
        const bool valid=r[0]>=0 && r[1]>=0 && r[2]>0 && r[3]>0 &&
            static_cast<std::uint64_t>(r[0])+r[2]<=width && static_cast<std::uint64_t>(r[1])+r[3]<=height;
        ImGui::BeginDisabled(!valid);
        const Rectangle box{{static_cast<std::uint32_t>(r[0]),static_cast<std::uint32_t>(r[1])},
            static_cast<std::uint32_t>(r[2]),static_cast<std::uint32_t>(r[3])};
        if (ImGui::Button("Crop")) operation(Crop{box});
        ImGui::SameLine();
        if (ImGui::Button("Fill rectangle")) {
            edits.push_back(ImageCommand{Selection{"rectangle",box}});
            operation(Fill{"rectangle",canvas.colour()});
        }
        if (ImGui::Button("Ellipse mask")) {
            canvas.mask="canvas";
            edits.push_back(ImageCommand{Selection{"canvas",Ellipse{box}}});
        }
        ImGui::EndDisabled();
    }
    ImGui::EndDisabled();
    if (!source && ImGui::CollapsingHeader("Native conversion",ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::TextWrapped("Conversion affects the project commit. Export PNG to keep full RGBA pixels.");
        bool changed=ImGui::Checkbox("Quantize palette",&canvas.quantize);
        changed|=ImGui::Checkbox("Discard hidden RGB",&canvas.discardHidden);
        changed|=ImGui::Checkbox("Threshold alpha",&canvas.thresholdAlpha);
        if (canvas.thresholdAlpha) changed|=ImGui::SliderInt("Cutoff",&canvas.threshold,1,255,"%d",ImGuiSliderFlags_AlwaysClamp);
        changed|=ImGui::Checkbox("Resize native canvas",&canvas.growCanvas);
        changed|=ImGui::Checkbox("Rebuild palette",&canvas.rebuildPalette);
        if (changed) {
            canvas.conversion={};
            hexInspector_.invalidate();
            auxiliaryPreviewRevision_=UINT64_MAX;
        }
        renderConversion(canvas,session,doc.previewRevision,editable);
        if (ImGui::Button("Validate")) {
            const auto validation=session.validate(readImageOptions(canvas.options()));
            doc.status=validation.valid()?"Native image is representable":validation.errors.front().message;
        }
    }
    if (!source && ImGui::CollapsingHeader("Export displayed PNG")) {
        ImGui::InputText("PNG path",doc.exportPath.data(),doc.exportPath.size());
        ImGui::BeginDisabled(doc.exportPath[0]=='\0');
        if (ImGui::Button("Export preview PNG")) {
            try {
                checkExportDestination(doc.exportPath.data());
                const auto preview=previewPixels(session,doc.previewMode,canvas);
                const StagedInput png{"png",graphics::PngWriter{}.encode(preview)};
                live::writeAssetExport({{"ok",true},{"output",png.describe()}},doc.exportPath.data());
                doc.status="PNG exported";
            } catch (const std::exception& error) { doc.status=error.what(); }
        }
        ImGui::EndDisabled();
    }
    if (!edits.empty()) applyAuxiliaryCommands(workspace,doc,std::move(edits));
}


void CacheExplorer::refreshAuxiliaryBinary() {
    const auto found=auxiliaryDocuments_.find(state_.selection.key);
    if (found==auxiliaryDocuments_.end() || !authoringHost_) return;
    auto& doc=found->second;
    if (!doc.fresh || !hexInspector_.needsDefinitionDraft(assets_.cache(),state_.selection,doc.previewRevision)) return;
    try {
        authoringHost_->tryAccess([&](auto& workspace) {
            const auto revision=workspace.documentRevision(doc.name);
            if (!revision || revision->previewRevision!=doc.previewRevision || revision->revision!=doc.revision) return;
            if (std::holds_alternative<ImageTarget>(doc.target)) {
                const auto options=doc.delivered ? workspace.committedOptions(doc.name) : doc.canvas.options();
                const auto compilation=workspace.imageInspection(doc.name).compile(readImageOptions(options));
                auto pair=assets::image::IndexedImageEncoder{}.encode(compilation.image);
                hexInspector_.setIndexedImageDraft(doc.previewRevision,std::move(pair.data),std::move(pair.index));
            } else {
                hexInspector_.setDefinitionDraft(T::Animation,doc.previewRevision,
                    assets::animation::FrameEncoder{}.encode(workspace.frameInspection(doc.name).draft()));
            }
        });
    } catch (const std::exception& error) {
        hexInspector_.clearDefinitionDraft();
        ImGui::TextWrapped("Draft encoding unavailable: %s",error.what());
    }
}
}
