#include "explorer/CacheExplorer.h"
#include "live/LiveWorkspace.h"
#include "animation/FrameEncoder.h"
#include "ui/PropertyTable.h"

#include <algorithm>
#include <optional>
#include <string>
#include <imgui.h>

namespace eld::elforge {
namespace framecmd = eld::forge::animation;
namespace {

using assets::animation::Frame;
using assets::animation::FrameSet;
using assets::animation::TransformType;

constexpr const char* types[]{"Pivot", "Translate", "Rotate", "Scale", "Unknown (4)", "Alpha"};

const char* channelHint(TransformType type) {
    switch (type) {
    case TransformType::Pivot: return "Offset from the centre of the selected vertex groups.";
    case TransformType::Translate: return "Move vertices in model units.";
    case TransformType::Rotate: return "256 units per turn around the current pivot.";
    case TransformType::Scale: return "128 keeps the original size on each axis.";
    case TransformType::Alpha: return "X changes face transparency in steps of 8. Y and Z are stored only.";
    case TransformType::Unknown4: return "Type 4 can be stored but has no preview effect.";
    }
    return "";
}

std::optional<std::size_t> frameChoice(const char* label, const FrameSet& set, int current, int exclude = -1) {
    std::optional<std::size_t> result;
    const auto caption = current >= 0 && current != exclude ? std::to_string(current) : "Choose frame";
    if (ImGui::BeginCombo(label, caption.c_str())) {
        for (std::size_t i = 0; i < set.frames.size(); ++i) {
            const auto& frame = set.frames[i];
            if (frame.id == exclude) continue;
            const auto row = std::to_string(frame.id) + " · " + std::to_string(frame.delay) + " cycles";
            if (ImGui::Selectable(row.c_str(), frame.id == current)) result = i;
            if (frame.id == current) ImGui::SetItemDefaultFocus();
        }
        ImGui::EndCombo();
    }
    return result;
}

void slotChoice(FrameEditor& editor, const FrameSet& set, const Frame* frame) {
    const auto& slots = set.skeleton.slots;
    if (slots.empty()) {
        ImGui::TextWrapped("Add a skeleton slot to edit transform channels.");
        return;
    }
    const auto label = [&](int index) {
        return std::to_string(index) + " · " + types[int(slots[index].type)];
    };
    if (ImGui::BeginCombo("Slot", label(editor.slot).c_str())) {
        for (int i = 0; i < int(slots.size()); ++i) {
            auto row = label(i);
            if (frame) {
                const auto value = std::ranges::find(frame->transforms, i, &assets::animation::FrameTransform::slot);
                row += value == frame->transforms.end() ? " · unset" :
                    " · " + std::to_string(value->x) + ", " + std::to_string(value->y) + ", " + std::to_string(value->z);
            }
            if (ImGui::Selectable(row.c_str(), i == editor.slot)) editor.selectSlot(set, frame, i);
            if (i == editor.slot) ImGui::SetItemDefaultFocus();
        }
        ImGui::EndCombo();
    }
}

std::optional<framecmd::FrameCommand> renderFrameControls(
    FrameEditor& editor, const FrameSet& set, const Frame* frame, bool published,
    bool globalIds, const auto& occupied, bool editable) {
    std::optional<framecmd::FrameCommand> edit;
    ImGui::PushItemWidth(std::max(84.f, ImGui::GetContentRegionAvail().x - 110.f));
    const auto& slots = set.skeleton.slots;
    // An input held over a live refresh must not replay its previous text.
    const auto revision = std::to_string(editor.revision.value_or(0));
    const bool channelsOpen = ImGui::CollapsingHeader("Channels", ImGuiTreeNodeFlags_DefaultOpen);
    if (channelsOpen) {
        slotChoice(editor, set, frame);
        if (frame && !slots.empty()) {
            const auto* current = editor.transform(*frame);
            ImGui::TextWrapped("%s", channelHint(slots[editor.slot].type));
            if (!current) ImGui::TextDisabled("No transform on this frame");
            ImGui::BeginDisabled(!editable);
            ImGui::PushID(revision.c_str());
            ImGui::PushID(editor.frameId);
            ImGui::PushID(editor.slot);
            ImGui::InputInt3("X / Y / Z", editor.components.data());
            ImGui::PopID();
            ImGui::PopID();
            ImGui::PopID();
            const auto [x,y,z] = editor.components;
            const bool valid = std::ranges::all_of(editor.components, [](int v) {
                return v >= -16384 && v <= 16383;
            });
            if (!valid) ImGui::TextWrapped("Channels must be between -16384 and 16383.");
            const assets::animation::FrameTransform transform{static_cast<std::uint16_t>(editor.slot), x,y,z};
            ImGui::BeginDisabled(!valid || (current && *current == transform));
            if (ImGui::Button("Set transform")) edit = framecmd::SetTransform{frame->id, transform};
            ImGui::EndDisabled();
            if (current) {
                if (ImGui::GetContentRegionAvail().x > 285.f) ImGui::SameLine();
                if (ImGui::Button("Remove transform")) edit = framecmd::RemoveTransform{frame->id, transform.slot};
            }
            ImGui::EndDisabled();
        }
    }

    ImGui::BeginDisabled(!editable);
    if (ImGui::CollapsingHeader("Skeleton", slots.empty() ? ImGuiTreeNodeFlags_DefaultOpen : 0)) {
        if (!channelsOpen) slotChoice(editor, set, frame);
        ImGui::TextWrapped("Slot changes affect all frames in this set.");
        ImGui::PushID(revision.c_str());
        ImGui::PushID(editor.slot);
        ImGui::Combo("Type", &editor.transformType, types, IM_ARRAYSIZE(types));
        ImGui::InputTextWithHint("Groups", "Space-separated IDs", editor.groups.data(), editor.groups.size());
        const auto groups = FrameEditor::parseGroups(editor.groups.data());
        if (!groups) ImGui::TextWrapped("Enter up to 255 space-separated group IDs from 0 to 255.");
        const auto type = static_cast<TransformType>(editor.transformType);
        const auto index = static_cast<std::uint16_t>(editor.slot);
        if (!slots.empty()) {
            ImGui::BeginDisabled(type == slots[index].type);
            if (ImGui::Button("Set type")) edit = framecmd::SetTransformType{index, type};
            ImGui::EndDisabled();
            ImGui::SameLine();
            ImGui::BeginDisabled(!groups || *groups == slots[index].groups);
            if (ImGui::Button("Set groups")) edit = framecmd::AssignGroups{index, *groups};
            ImGui::EndDisabled();
        }
        ImGui::BeginDisabled(slots.size() >= 255 || !groups);
        if (ImGui::Button("Append slot"))
            edit = framecmd::InsertSlot{static_cast<std::uint16_t>(slots.size()), {type, *groups}};
        if (!slots.empty()) {
            ImGui::SameLine();
            if (ImGui::Button("Insert before")) edit = framecmd::InsertSlot{index, {type, *groups}};
        }
        ImGui::EndDisabled();
        if (!slots.empty()) {
            if (ImGui::Button("Remove slot…")) ImGui::OpenPopup("RemoveSlot");
            if (ImGui::BeginPopup("RemoveSlot")) {
                ImGui::Text("Remove slot %u and its transforms from all frames?", unsigned(index));
                if (ImGui::Button("Remove slot")) {
                    edit = framecmd::RemoveSlot{index};
                    ImGui::CloseCurrentPopup();
                }
                ImGui::SameLine();
                if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
                ImGui::EndPopup();
            }
        }
        ImGui::PopID();
        ImGui::PopID();
    }

    if (ImGui::CollapsingHeader("Frames", ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::PushID(revision.c_str());
        ImGui::PushID(editor.frameId);
        ImGui::InputInt("Delay", &editor.delay);
        ImGui::PopID();
        ImGui::PopID();
        const bool delayValid = editor.delay >= 0 && editor.delay <= 255;
        if (!delayValid) ImGui::TextWrapped("Delay must be 0 to 255 client cycles.");
        else ImGui::TextDisabled("%d cycles · %u ms", editor.delay,
            unsigned(std::max(1,editor.delay)) * graphics::AnimationPlayer::ClientCycleMilliseconds);
        if (frame) {
            ImGui::BeginDisabled(!delayValid || editor.delay == frame->delay);
            if (ImGui::Button("Set delay"))
                edit = framecmd::SetDelay{frame->id, static_cast<std::uint8_t>(editor.delay)};
            ImGui::EndDisabled();
            if (!published) {
                ImGui::SameLine();
                if (ImGui::Button("Delete frame")) edit = framecmd::DeleteFrame{frame->id};
            } else ImGui::TextDisabled("Published frame IDs are retained");
            if (set.frames.size() > 1) {
                if (auto i = frameChoice("Copy from", set, editor.copyFrom, frame->id))
                    editor.copyFrom = set.frames[*i].id;
                ImGui::BeginDisabled(editor.copyFrom < 0 || editor.copyFrom == frame->id);
                if (ImGui::Button("Copy transforms"))
                    edit = framecmd::CopyTransforms{static_cast<std::uint16_t>(editor.copyFrom), frame->id};
                ImGui::EndDisabled();
            }
        }
        if (ImGui::TreeNodeEx("Add frame", frame ? 0 : ImGuiTreeNodeFlags_DefaultOpen)) {
            bool unused = false;
            try {
                if (editor.suggestFrameId) {
                    editor.newFrameId = FrameEditor::freeId(set, occupied);
                    editor.suggestFrameId = false;
                }
                ImGui::InputInt("New ID", &editor.newFrameId);
                unused = editor.newFrameId >= 0 && editor.newFrameId <= UINT16_MAX &&
                    std::ranges::find(set.frames, editor.newFrameId, &Frame::id) == set.frames.end() &&
                    !occupied(static_cast<std::uint16_t>(editor.newFrameId));
                if (!unused) ImGui::TextWrapped("Choose an unused frame ID from 0 to 65535.");
                else if (!globalIds) ImGui::TextWrapped("The project assigns global IDs on commit.");
            } catch (const std::exception& error) {
                ImGui::TextWrapped("Cannot check project frame IDs. %s", error.what());
            }
            const auto id = static_cast<std::uint16_t>(editor.newFrameId);
            ImGui::BeginDisabled(!unused || !delayValid);
            if (ImGui::Button("Create frame"))
                edit = framecmd::CreateFrame{id, static_cast<std::uint8_t>(editor.delay)};
            ImGui::EndDisabled();
            if (frame) {
                ImGui::SameLine();
                ImGui::BeginDisabled(!unused);
                if (ImGui::Button("Duplicate")) edit = framecmd::DuplicateFrame{frame->id, id};
                ImGui::EndDisabled();
            }
            ImGui::TreePop();
        }
    }
    ImGui::EndDisabled();
    ImGui::PopItemWidth();
    return edit;
}

}

void CacheExplorer::renderAuxiliaryPlayback() {
    auto& player = animationPlayer_;
    const auto& animation = player.animation();
    if (!animation || animation->frames.empty()) return;

    if (ImGui::Button(player.isPlaying() ? "Pause" : "Play")) {
        if (!player.isPlaying() && player.isComplete()) player.restart();
        player.setPlaying(!player.isPlaying());
        rebuildAnimationFrame();
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(!player.isLooping() && player.frameIndex() == 0);
    if (ImGui::Button("Prev")) {
        player.pause();
        if (player.stepBackward()) rebuildAnimationFrame();
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Next")) {
        player.pause();
        if (player.stepForward()) rebuildAnimationFrame();
    }
    ImGui::SameLine();
    bool loop = player.isLooping();
    if (ImGui::Checkbox("Loop", &loop)) {
        player.setLooping(loop);
        rebuildAnimationFrame();
    }

    double time = player.sampleMilliseconds();
    const double start = 0, end = animation->durationMilliseconds() - (player.isLooping() ? 1 : 0);
    ImGui::SetNextItemWidth(-1.f);
    if (ImGui::SliderScalar("##FrameTimeline", ImGuiDataType_Double, &time, &start, &end,
                            "%.0f ms", ImGuiSliderFlags_AlwaysClamp)) {
        player.pause();
        player.seekMilliseconds(time);
        rebuildAnimationFrame();
    }
    float speed = player.speed();
    ImGui::SetNextItemWidth(85.f);
    if (ImGui::SliderFloat("##PlaybackSpeed", &speed, .1f, 3.f, "%.2fx", ImGuiSliderFlags_AlwaysClamp))
        player.setSpeed(speed);
    if (ImGui::GetContentRegionAvail().x > 255.f) ImGui::SameLine();
    ImGui::TextDisabled("%zu / %zu · ID %u · %u ms", player.frameIndex()+1, player.frameCount(),
        unsigned(player.currentFrame()->frame().id), player.currentFrameDurationMilliseconds());
}

void CacheExplorer::renderFrameDocument(eld::forge::live::Workspace& workspace, AuxiliaryDocument& doc) {
    // Read the live session under the host lock. A command may replace it, so
    // collect the complete UI action and submit only after the last read.
    const bool source = &doc == &frameSource_;
    if (!source && !doc.fresh) {
        // Undo, redo or another participant may have changed the slot count
        // since this viewport was prepared. Wait for its matching snapshot.
        const auto current = workspace.documentRevision(doc.name);
        if (!current || current->previewRevision != doc.previewRevision || current->revision != doc.revision) return;
    }
    const auto& session = source ? *frameSourceSession_ : workspace.frameInspection(doc.name);
    const auto& set = session.draft();
    auto& editor = doc.frameEditor;
    const auto fieldLinks = [&](const std::string& label) {
        return source ? hexInspector_.propertyLinks(assets_.cache(), state_.selection, label, {}) :
                        hexInspector_.draftFieldLinks(label, doc.previewRevision);
    };
    ImGui::Separator();
    {
        ui::PropertyTable properties("FrameProperties");
        const auto frames = fieldLinks("Frame count");
        const auto slots = fieldLinks("Slot count");
        if (ui::PropertyTable::matches("Frames"))
            properties.editRow("Frames", 0, [&]{ImGui::Text("%zu",set.frames.size());}, &frames);
        if (ui::PropertyTable::matches("Skeleton slots"))
            properties.editRow("Skeleton slots", 0, [&]{ImGui::Text("%zu",set.skeleton.slots.size());}, &slots);
    }
    renderAnimationModelPicker(doc.modelId);
    renderAuxiliaryPlayback();

    const bool playable = !set.frames.empty() && animationPlayer_.frameCount() == set.frames.size() &&
        animationPlayer_.animation() && !animationPlayer_.animation()->clip;
    std::size_t index = 0;
    if (playable) index = animationPlayer_.frameIndex();
    else if (const auto it = std::ranges::find(set.frames, editor.frameId, &Frame::id); it != set.frames.end())
        index = std::size_t(it - set.frames.begin());

    ImGui::PushID(doc.selection.key.c_str());
    const Frame* frame = nullptr;
    if (!set.frames.empty()) {
        if (auto i = frameChoice("Frame", set, set.frames[index].id)) {
            index = *i;
            if (playable) {
                animationPlayer_.pause();
                animationPlayer_.seek(index);
                rebuildAnimationFrame();
            }
        }
        frame = &set.frames[index];
        ui::PropertyTable properties("SelectedFrameProperties");
        const auto label = "Frame " + std::to_string(frame->id);
        const auto idLinks = fieldLinks(label + " id");
        const auto delayLinks = fieldLinks(label + " delay");
        properties.editRow("ID",0,[&]{ImGui::Text("%u",unsigned(frame->id));},&idLinks);
        properties.editRow("Native delay",0,[&]{ImGui::Text("%u",unsigned(frame->delay));},&delayLinks);
    }
    editor.sync(set, frame, doc.previewRevision);
    const bool playing = playable && animationPlayer_.isPlaying();
    if (playing) ImGui::TextDisabled("Pause or scrub to edit a pose");
    const bool global = std::get<framecmd::FrameTarget>(doc.target).fileId.has_value();
    const auto occupied = [&](std::uint16_t id) {
        return global && projectAssets().frames.owningFrameSet(id).has_value();
    };
    auto command = renderFrameControls(editor, set, frame, frame && session.isPublished(frame->id),
                                        global, occupied, doc.fresh && !doc.delivered && !playing);
    if (ImGui::Button("Validate")) {
        try {
            const auto bytes = assets::animation::FrameEncoder{}.encode(set);
            doc.status = "Native encoding: " + std::to_string(bytes.size()) + " bytes";
        } catch (const std::exception& error) { doc.status = error.what(); }
    }
    ImGui::PopID();
    if (!command) return;

    // Preserve selection across the first edit, when the source view is
    // copied into a new draft. A rejected command keeps the original form.
    const auto previous = editor;
    if (std::holds_alternative<framecmd::CreateFrame>(*command) ||
        std::holds_alternative<framecmd::DuplicateFrame>(*command)) {
        editor.frameId = editor.newFrameId;
        editor.suggestFrameId = true;
    } else if (std::holds_alternative<framecmd::DeleteFrame>(*command)) {
        editor.frameId = set.frames.size() == 1 ? -1 : set.frames[index + 1 < set.frames.size() ? index + 1 : index - 1].id;
    } else if (const auto* insert = std::get_if<framecmd::InsertSlot>(&*command)) {
        editor.slot = insert->slot;
    }
    editor.revision.reset();
    applyAuxiliaryCommands(workspace,doc,{eld::forge::Command{std::move(*command)}});
    if (doc.fresh) editor = previous;
}

}
