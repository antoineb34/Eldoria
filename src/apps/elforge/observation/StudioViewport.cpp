#include "observation/StudioViewport.h"

#include <algorithm>
#include <array>
#include <cmath>

#include "model/ModelSession.h"

namespace eld::elforge {

namespace {

using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

constexpr auto CanvasBackground = IM_COL32(24,33,41,255);

bool isModel(const LiveDraft& draft) {
    return draft.family == "model" || draft.family == "new_model" || draft.family == "import_model" || draft.family == "fit_model";
}

bool isImage(const LiveDraft& draft) {
    return draft.family == "texture" || draft.family == "sprite" || draft.family == "new" ||
           draft.family == "import" || draft.family == "title";
}

}

Texture upload(SDL_Renderer* renderer, const graphics::RgbaImage& image) {
    Texture texture(SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC,
        image.width, image.height), SDL_DestroyTexture);
    if (!texture || !SDL_UpdateTexture(texture.get(), nullptr, image.pixels.data(), image.width * 4))
        throw std::runtime_error(SDL_GetError());
    SDL_SetTextureScaleMode(texture.get(), SDL_SCALEMODE_NEAREST);
    SDL_SetTextureBlendMode(texture.get(), SDL_BLENDMODE_BLEND);
    return texture;
}

bool isWorld(const StudioDraft& draft) {
    if (const auto* live = std::get_if<LiveDraft>(&draft)) return live->family == "world";
    return std::holds_alternative<forge::CaptureScene>(draft);
}

bool isRenderable(const StudioDraft& draft) {
    if (const auto* live = std::get_if<LiveDraft>(&draft))
        return isWorld(draft) || isModel(*live) || isImage(*live);
    return std::holds_alternative<forge::CaptureScene>(draft) || std::holds_alternative<ObservedModel>(draft) ||
           std::holds_alternative<ObservedImage>(draft);
}

void Pane::cancel() {
    if (worker) worker->cancelPending();
    minimumRequest = lastRequest + 1;
    requested.reset();
    dirty = true;
}

void Pane::select(std::size_t next) {
    if (channel == next) return;
    channel = next;
    cancel();
    if (followCamera) options.camera = StudioCamera{};
    player.reset();
    options.compiled = false;
    options.imageSurface = false;
    frame = {};
    texture.reset();
}

void Pane::prepare(SDL_Renderer* renderer, const DraftObservation& snapshot, const std::shared_ptr<LiveObservation>& live) {
    if (paused) return;
    if (snapshot.scene && requested != snapshot.scene) {
        const bool changedFamily = !requested || requested->draft.index() != snapshot.scene->draft.index() ||
            (std::holds_alternative<LiveDraft>(requested->draft) &&
             std::get<LiveDraft>(requested->draft).name != std::get<LiveDraft>(snapshot.scene->draft).name);
        if (changedFamily) {
            if (followCamera) options.camera = StudioCamera{};
            options.compiled = false;
            options.imageSurface = false;
        }
        if (followCamera && snapshot.scene->cameraView) {
            options.camera = StudioCamera{.view = *snapshot.scene->cameraView};
        }
        requested = snapshot.scene;
        player.reset();
        if (const auto* model = std::get_if<ObservedModel>(&requested->draft); model && model->animation) {
            player = model->animation->player;
            player->pause();
            options.animationTime = 0;
        }
        minimumRequest = lastRequest + 1;
        frameNumber = 0;
        options.imageFrame.reset();
        dirty = true;
    }
    if (!requested) return;
    if (!isRenderable(requested->draft) && !std::holds_alternative<LiveDraft>(requested->draft)) return;
    if (!worker) worker = std::make_unique<StudioPreviewWorker>();
    if (auto result = worker->take(); result && result->request >= minimumRequest) {
        auto& next = result->frame;
        error = next.error;
        if (next.error.empty() && !next.image.pixels.empty() && next.draft == requested) {
            try {
                texture = upload(renderer, next.image);
                frame = std::move(next);
            } catch (const std::exception& failure) {
                error = failure.what();
            }
        } else if (next.error.empty() && !next.detail.empty() && next.draft == requested) {
            frame = std::move(next);
            texture.reset();
        } else if (next.error.empty() && next.focus) {
            options.camera.focus = next.focus;
            options.camera.distance = frame.origin ? 12.f : std::optional<float>{};
            options.camera.free.reset();
            dirty = true;
        }
    }
    const auto interval = std::holds_alternative<LiveDraft>(requested->draft) ? 150ms : 48ms;
    if (!dirty || Clock::now() - requestedAt < interval) return;
    requestedAt = Clock::now();
    options.followWorkingArea = followCamera;
    options.worldOrigin = frame.draft && frame.draft->asset == requested->asset ? frame.origin : std::nullopt;
    options.worldPlane = frame.plane;
    lastRequest = worker->submit([draft = requested, settings = options, live] {
        if (std::holds_alternative<LiveDraft>(draft->draft)) return live->preview(draft,settings);
        return renderStudioFrame(draft, settings);
    });
    dirty = false;
}
Canvas imageCanvas(const char* id, SDL_Texture* texture, std::uint32_t width, std::uint32_t height,
                   ImVec2 available, float zoom, ImVec2 pan, bool grid, bool alpha) {
    available.x = std::max(available.x, 1.f);
    available.y = std::max(available.y, 1.f);
    const auto area = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton(id, available, ImGuiButtonFlags_MouseButtonLeft |
        ImGuiButtonFlags_MouseButtonRight | ImGuiButtonFlags_MouseButtonMiddle);
    auto* draw = ImGui::GetWindowDrawList();
    const ImVec2 end{area.x + available.x, area.y + available.y};
    draw->AddRectFilled(area, end, CanvasBackground, 4.f);
    if (!texture || !width || !height) return {area, available, ImGui::IsItemHovered()};
    const auto scale = zoom * std::min(available.x / width, available.y / height);
    const ImVec2 size{width * scale, height * scale};
    const ImVec2 start{area.x + (available.x-size.x)*.5f + pan.x, area.y + (available.y-size.y)*.5f + pan.y};
    const ImVec2 finish{start.x+size.x, start.y+size.y};
    draw->PushClipRect(area, end, true);
    if (alpha) {
        constexpr float step = 12.f;
        draw->AddRectFilled(start, finish, IM_COL32(81,86,91,255));
        for (float y = std::max(start.y, area.y); y < std::min(finish.y,end.y); y += step) {
            for (float x = std::max(start.x, area.x); x < std::min(finish.x,end.x); x += step) {
                if ((int((x-start.x)/step) + int((y-start.y)/step)) % 2 == 0)
                    draw->AddRectFilled({x,y},{std::min(x+step,finish.x),std::min(y+step,finish.y)},IM_COL32(53,59,65,255));
            }
        }
    }
    draw->AddImage(static_cast<ImTextureID>(reinterpret_cast<std::uintptr_t>(texture)), start, finish);
    if (grid && scale >= 5.f) {
        for (float x = start.x; x < finish.x; x += scale)
            draw->AddLine({x,start.y},{x,finish.y},IM_COL32(20,25,28,150));
        for (float y = start.y; y < finish.y; y += scale)
            draw->AddLine({start.x,y},{finish.x,y},IM_COL32(20,25,28,150));
    }
    draw->PopClipRect();
    return {start, size, ImGui::IsItemHovered() || ImGui::IsItemActive()};
}

void moveImage(const Canvas& canvas, float& zoom, ImVec2& pan) {
    if (!canvas.hovered) return;
    const auto& io = ImGui::GetIO();
    if (io.MouseWheel) zoom = std::clamp(zoom * std::pow(1.15f, io.MouseWheel), .2f, 48.f);
    if (ImGui::IsMouseDragging(ImGuiMouseButton_Left) || ImGui::IsMouseDragging(ImGuiMouseButton_Middle)) {
        pan.x += io.MouseDelta.x;
        pan.y += io.MouseDelta.y;
    }
}

constexpr std::array Views{forge::CaptureView::Iso, forge::CaptureView::Front, forge::CaptureView::Back,
    forge::CaptureView::Left, forge::CaptureView::Right, forge::CaptureView::Top, forge::CaptureView::Ground};

namespace {

void cameraMenu(Pane& pane, bool world) {
    if (!ImGui::BeginPopup("Camera controls")) return;
    constexpr std::array<const char*, 7> names{"Isometric","Front","Rear","Left","Right","Overhead","Ground level"};
    for (std::size_t i = 0; i < Views.size(); ++i) {
        if (i == 6 && !world) continue;
        if (ImGui::MenuItem(names[i])) {
            pane.options.camera.free.reset();
            pane.options.camera.view = Views[i];
            pane.options.camera.distance.reset();
            pane.followCamera = false;
            pane.dirty = true;
        }
    }
    if (ImGui::MenuItem("Reset camera")) {
        pane.options.camera = StudioCamera{};
        pane.followCamera = true;
        pane.dirty = true;
    }
    if (ImGui::MenuItem(world ? "Focus working region" : "Fit model")) {
        pane.options.camera.free.reset();
        pane.options.camera.distance.reset();
        pane.options.camera.focus.reset();
        if (world && pane.frame.bounds) {
            const auto& bounds = *pane.frame.bounds;
            pane.options.camera.distance = std::max(82.f, (bounds.maximum - bounds.minimum).length());
        }
        pane.dirty = true;
    }
    if (ImGui::MenuItem("Save camera bookmark", nullptr, false, pane.bookmarks.size() < 8)) {
        pane.bookmarks.push_back(pane.options.camera);
    }
    for (std::size_t i = 0; i < pane.bookmarks.size(); ++i) {
        const auto label = "Bookmark " + std::to_string(i + 1);
        if (ImGui::MenuItem(label.c_str())) {
            pane.options.camera = pane.bookmarks[i];
            pane.followCamera = false;
            pane.dirty = true;
        }
    }
    ImGui::SetNextItemWidth(140.f);
    ImGui::SliderFloat("Movement speed", &pane.options.camera.speed, .5f, 100.f, "%.1f", ImGuiSliderFlags_Logarithmic);
    ImGui::TextDisabled("Drag to orbit · middle drag to pan · wheel to zoom");
    ImGui::TextDisabled("WASD to fly · Q/E for height · double-click to focus");
    ImGui::EndPopup();
}

bool worldOverview(Pane& pane, Canvas canvas) {
    const auto& frame = pane.frame;
    if (!frame.origin || !frame.camera || frame.regions.empty() || canvas.size.x < 320.f) return false;
    int xmin = 255, xmax = 0, ymin = 255, ymax = 0;
    for (const auto id : frame.regions) {
        xmin = std::min(xmin, id >> 8);
        xmax = std::max(xmax, id >> 8);
        ymin = std::min(ymin, id & 255);
        ymax = std::max(ymax, id & 255);
    }
    const float tile = 104.f / std::max(xmax - xmin + 1, ymax - ymin + 1);
    const ImVec2 origin{canvas.origin.x + canvas.size.x - 116.f, canvas.origin.y + 12.f};
    auto* draw = ImGui::GetWindowDrawList();
    draw->AddRectFilled({origin.x-4,origin.y-4},{origin.x+108,origin.y+108},IM_COL32(16,23,29,228),4);
    const auto mouse = ImGui::GetMousePos();
    const bool hovered = canvas.hovered && mouse.x >= origin.x && mouse.x < origin.x+104 &&
                         mouse.y >= origin.y && mouse.y < origin.y+104;
    for (const auto id : frame.regions) {
        const ImVec2 a{origin.x + ((id >> 8)-xmin)*tile, origin.y + (ymax-(id & 255))*tile};
        const ImVec2 b{a.x+tile,a.y+tile};
        draw->AddRectFilled(a,b,IM_COL32(49,77,78,255));
        draw->AddRect(a,b,IM_COL32(99,144,137,255));
        if (hovered && mouse.x >= a.x && mouse.x < b.x && mouse.y >= a.y && mouse.y < b.y) {
            ImGui::SetTooltip("Region %u · click to focus",id);
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                pane.options.camera.focus = math::Vec3{float((id >> 8)*64+32-frame.origin->x),
                    frame.focus ? frame.focus->y : 0.f,float(frame.origin->y-((id & 255)*64+32))};
                pane.options.camera.free.reset();
                pane.options.camera.distance = 56.f;
                pane.followCamera = false;
                pane.dirty = true;
            }
        }
    }
    const auto point = [&](math::Vec3 world) {
        const auto x = (frame.origin->x+world.x) / 64.f - xmin;
        const auto y = ymax+1.f - (frame.origin->y-world.z) / 64.f;
        return ImVec2{origin.x + std::clamp(x*tile,0.f,104.f), origin.y + std::clamp(y*tile,0.f,104.f)};
    };
    if (frame.focus) draw->AddCircleFilled(point(*frame.focus),4.f,IM_COL32(107,227,174,255));
    draw->AddCircleFilled(point(frame.camera->position),4.f,IM_COL32(255,187,99,255));
    return hovered;
}

void frameInspector(Pane& pane, const assets::animation::FrameSet& set) {
    ImGui::Text("%zu frames · %zu skeleton slots", set.frames.size(), set.skeleton.slots.size());
    if (!set.frames.empty()) {
        ImGui::SliderInt("Frame", &pane.frameNumber, 0, static_cast<int>(set.frames.size()-1));
        const auto& frame = set.frames.at(pane.frameNumber);
        ImGui::Text("Native ID %u · delay %u", frame.id, frame.delay);
        if (ImGui::BeginTable("Transforms", 4, ImGuiTableFlags_RowBg)) {
            for (const auto* name : {"Slot","Type","Groups","XYZ"}) ImGui::TableSetupColumn(name);
            ImGui::TableHeadersRow();
            for (const auto& transform : frame.transforms) {
                const auto& slot = set.skeleton.slots.at(transform.slot);
                ImGui::TableNextRow();
                ImGui::TableNextColumn(); ImGui::Text("%u", transform.slot);
                ImGui::TableNextColumn(); ImGui::Text("%u", static_cast<unsigned>(slot.type));
                ImGui::TableNextColumn(); ImGui::Text("%zu", slot.groups.size());
                ImGui::TableNextColumn(); ImGui::Text("%d, %d, %d", transform.x, transform.y, transform.z);
            }
            ImGui::EndTable();
        }
    }
}

void animationControls(Pane& pane, const ObservedModel& model) {
    if (!pane.player || pane.options.compiled) return;
    auto& player = *pane.player;
    ImGui::TextColored(Muted,"%s",model.clip.c_str());
    ImGui::SameLine();
    if (ImGui::SmallButton(player.isPlaying() ? "Pause" : "Play")) {
        if (player.isComplete()) player.restart();
        player.setPlaying(!player.isPlaying());
    }
    ImGui::SameLine();
    bool loop = player.looping();
    if (ImGui::Checkbox("Loop", &loop)) player.setLooping(loop);
    ImGui::SameLine();
    float speed = player.speed();
    ImGui::SetNextItemWidth(75.f);
    if (ImGui::SliderFloat("Speed", &speed, .25f, 4.f, "%.2fx")) player.setSpeed(speed);
    int frame = static_cast<int>(player.frameIndex());
    ImGui::SetNextItemWidth(-1);
    if (ImGui::SliderInt("##timeline", &frame, 0, static_cast<int>(player.frameCount())-1, "Frame %d")) {
        player.pause();
        player.seek(frame);
    }
    player.update(static_cast<std::uint64_t>(std::min(ImGui::GetIO().DeltaTime, .1f)*1000));
    const auto time = player.sampleMilliseconds();
    if (pane.options.animationTime != time) {
        pane.options.animationTime = time;
        pane.dirty = true;
    }
}

void materialsMenu(Pane& pane, const ObservedModel& model) {
    if (ImGui::SmallButton("Materials")) ImGui::OpenPopup("Model materials");
    if (!ImGui::BeginPopup("Model materials")) return;
    const auto& capture = pane.options.compiled && model.compiled ? *model.compiled : model.editable;
    const auto& materials = capture.scene.objects.front().model->materials;
    const auto rows = std::min<std::size_t>(materials.size(),32);
    for (std::size_t i = 0; i < rows; ++i) {
        ImGui::PushID(static_cast<int>(i));
        const auto& material = materials[i];
        const auto& c = material.baseColor;
        ImGui::ColorButton("##color",{c.x,c.y,c.z,c.w},ImGuiColorEditFlags_NoPicker,{16,16});
        ImGui::SameLine();
        if (material.texture) ImGui::Text("Material %zu · texture %u × %u",i,material.texture->width,material.texture->height);
        else ImGui::Text("Material %zu · color",i);
        ImGui::PopID();
    }
    if (rows < materials.size()) ImGui::TextDisabled("%zu additional materials",materials.size()-rows);
    ImGui::EndPopup();
}

void paneControls(Pane& pane, const ObservedScene& draft) {
    const bool world = isWorld(draft.draft);
    if (const auto* live = std::get_if<LiveDraft>(&draft.draft); live && isImage(*live)) {
        ImGui::Checkbox("Pixel grid",&pane.grid);
        return;
    }
    if (const auto* image = std::get_if<ObservedImage>(&draft.draft)) {
        constexpr std::array modes{forge::PreviewKind::Modified, forge::PreviewKind::Original,
            forge::PreviewKind::SideBySide, forge::PreviewKind::Difference, forge::PreviewKind::Palette,
            forge::PreviewKind::Tiled, forge::PreviewKind::Sheet};
        constexpr const char* names = "Draft\0Original\0Side by side\0Difference\0Palette\0Tiled\0Sprite sheet\0";
        int index = std::ranges::find(modes, pane.options.image) - modes.begin();
        ImGui::SetNextItemWidth(140.f);
        if (ImGui::Combo("##image", &index, names)) {
            pane.options.image = modes.at(index);
            pane.options.imageFrame.reset();
            pane.dirty = true;
        }
        ImGui::SameLine();
        ImGui::Checkbox("Pixel grid", &pane.grid);
        ImGui::SameLine();
        pane.dirty |= ImGui::Checkbox("Surface", &pane.options.imageSurface);
        ImGui::TextDisabled("%s",image->description.c_str());
        if (!pane.options.imageSurface) {
            if (image->frames > 1) {
                int frame = pane.options.imageFrame ? static_cast<int>(*pane.options.imageFrame) : -1;
                if (ImGui::SliderInt("Sprite frame",&frame,-1,static_cast<int>(image->frames)-1,
                                     frame < 0 ? "Draft view" : "%d")) {
                    pane.options.imageFrame = frame < 0 ? std::nullopt : std::optional<std::size_t>(frame);
                    pane.dirty = true;
                }
            }
            return;
        }
    }
    if (ImGui::SmallButton("Camera")) ImGui::OpenPopup("Camera controls");
    cameraMenu(pane, world);
    ImGui::SameLine();
    if (ImGui::Checkbox("Follow camera", &pane.followCamera)) {
        if (pane.followCamera) {
            pane.options.camera = StudioCamera{.view=draft.cameraView.value_or(forge::CaptureView::Iso),
                                                .speed=pane.options.camera.speed};
        }
        pane.dirty = true;
    }
    if (const auto* live = std::get_if<LiveDraft>(&draft.draft); live && isModel(*live)) {
        ImGui::SameLine();
        pane.dirty |= ImGui::Checkbox("Native compiled",&pane.options.compiled);
    }
    if (const auto* model = std::get_if<ObservedModel>(&draft.draft)) {
        ImGui::SameLine();
        ImGui::BeginDisabled(!model->compiled.has_value());
        pane.dirty |= ImGui::Checkbox("Native compiled", &pane.options.compiled);
        ImGui::EndDisabled();
        pane.dirty |= ImGui::Checkbox("Wireframe", &pane.options.wire);
        ImGui::SameLine();
        pane.dirty |= ImGui::Checkbox("Vertices", &pane.options.vertices);
        ImGui::SameLine();
        pane.dirty |= ImGui::Checkbox("Normals", &pane.options.normals);
        ImGui::SameLine();
        materialsMenu(pane,*model);
        animationControls(pane, *model);
    }
}

void navigate(Pane& pane, Canvas display, const std::shared_ptr<LiveObservation>& live) {
    if (!display.hovered || !pane.frame.camera || !pane.requested) return;
    auto& camera = pane.options.camera;
    const auto& shown = *pane.frame.camera;
    const auto& io = ImGui::GetIO();
    const bool remote = pane.frame.draft && std::holds_alternative<LiveDraft>(pane.frame.draft->draft);
    const float handedness = remote ? -1.f : 1.f;
    if (io.MouseWheel) {
        if (remote && pane.followCamera && !camera.focus) camera.focus = pane.frame.focus;
        forge::CaptureScene bounds{.origin = pane.frame.origin, .focus = pane.frame.focus, .bounds = pane.frame.bounds};
        camera.zoom(io.MouseWheel, bounds, shown);
        pane.followCamera = false;
        pane.dirty = true;
    }
    if (ImGui::IsMouseDragging(ImGuiMouseButton_Left) || ImGui::IsMouseDragging(ImGuiMouseButton_Right)) {
        if (remote && pane.followCamera && !camera.focus) camera.focus = pane.frame.focus;
        camera.orbit(io.MouseDelta.x, io.MouseDelta.y);
        pane.followCamera = false;
        pane.dirty = true;
    }
    if (ImGui::IsMouseDragging(ImGuiMouseButton_Middle)) {
        const float scale = camera.distance.value_or(pane.frame.origin ? 70.f : 16.f) / std::max(1.f,display.size.y);
        camera.move(shown, {-io.MouseDelta.x*scale*handedness,io.MouseDelta.y*scale,0});
        pane.followCamera = false;
        pane.dirty = true;
    }
    if (!io.WantTextInput) {
        const auto axis = [](ImGuiKey positive, ImGuiKey negative) {
            return float(ImGui::IsKeyDown(positive)) - float(ImGui::IsKeyDown(negative));
        };
        const math::Vec3 motion{axis(ImGuiKey_D,ImGuiKey_A)*handedness,axis(ImGuiKey_E,ImGuiKey_Q),axis(ImGuiKey_W,ImGuiKey_S)};
        if (motion.length() > 0.f) {
            camera.move(shown, motion.normalized() * camera.speed * std::min(io.DeltaTime, .08f));
            pane.followCamera = false;
            pane.dirty = true;
        }
    }
    if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && pane.worker && pane.frame.draft) {
        StudioFrame shownFrame{.draft=pane.frame.draft,.camera=shown,.origin=pane.frame.origin,.plane=pane.frame.plane};
        const auto x = (io.MousePos.x-display.origin.x)*shown.viewportWidth/display.size.x;
        const auto y = (io.MousePos.y-display.origin.y)*shown.viewportHeight/display.size.y;
        if (x >= 0 && y >= 0 && x < shown.viewportWidth && y < shown.viewportHeight) {
            pane.followCamera = false;
            pane.lastRequest = pane.worker->submit([shownFrame, x, y, compiled=pane.options.compiled, live]{
                const auto focus = std::holds_alternative<LiveDraft>(shownFrame.draft->draft)
                    ? live->pick(shownFrame,x,y,compiled) : pickStudioFocus(shownFrame,x,y,compiled);
                return StudioFrame{.focus = focus};
            });
        }
    }
}

}

void renderPane(Pane& pane, const std::vector<Channel>& channels, ImVec2 size, bool compact, bool canPin,
                const std::shared_ptr<LiveObservation>& live) {
    ImGui::BeginChild("Preview", size, ImGuiChildFlags_Borders);
    const auto& channel = channels[pane.channel];
    if (canPin) {
        ImGui::SetNextItemWidth(std::min(160.f,std::max(88.f,ImGui::GetContentRegionAvail().x*.66f)));
        if (ImGui::BeginCombo("##source",channel.source.name.c_str())) {
            if (ImGui::Selectable("Automatic",!pane.pinned)) pane.pinned = false;
            for (std::size_t i = 0; i < channels.size(); ++i) {
                ImGui::PushID(static_cast<int>(i));
                if (ImGui::Selectable(channels[i].source.name.c_str(),pane.pinned && i == pane.channel)) {
                    pane.pinned = true;
                    pane.select(i);
                }
                ImGui::PopID();
            }
            ImGui::EndCombo();
        }
    } else ImGui::TextColored(Accent,"%s",channel.source.name.c_str());
    ImGui::SameLine();
    if (pane.frame.draft) ImGui::TextDisabled("Preview %llu",static_cast<unsigned long long>(pane.frame.draft->generation));
    if (!pane.requested) {
        ImGui::TextWrapped("%s",channel.snapshot.error.empty() ? "Waiting for the source file" : channel.snapshot.error.c_str());
        ImGui::EndChild();
        return;
    }
    const auto& draft = *pane.requested;
    ImGui::TextUnformatted(draft.asset.c_str());
    if (!pane.error.empty()) ImGui::TextColored(Warning,"%s",pane.error.c_str());
    if (const auto* definition = std::get_if<std::string>(&draft.draft)) {
        ImGui::TextUnformatted(definition->c_str());
    } else if (const auto* frames = std::get_if<assets::animation::FrameSet>(&draft.draft)) {
        frameInspector(pane, *frames);
    } else if (!isRenderable(draft.draft)) {
        const auto& remote = std::get<LiveDraft>(draft.draft);
        ImGui::TextUnformatted(pane.frame.draft == pane.requested ? pane.frame.detail.c_str() : remote.target.c_str());
    } else {
        if (!compact) paneControls(pane, draft);
        const auto area = ImGui::GetContentRegionAvail();
        const auto width = static_cast<std::uint32_t>(std::clamp(area.x, 192.f, compact ? 320.f : 720.f));
        const auto height = static_cast<std::uint32_t>(std::clamp(area.y - 23.f, 144.f, compact ? 220.f : 460.f));
        if (pane.options.width != width || pane.options.height != height) {
            pane.options.width = width; pane.options.height = height;
            pane.dirty = true;
        }
        const auto* remote = std::get_if<LiveDraft>(&draft.draft);
        const bool image = (std::holds_alternative<ObservedImage>(draft.draft) && !pane.options.imageSurface) ||
            (remote && isImage(*remote));
        const auto canvas = imageCanvas("Canvas", pane.texture.get(), pane.frame.image.width, pane.frame.image.height,
            {area.x, area.y - 23.f}, image ? pane.imageZoom : 1.f, image ? pane.imagePan : ImVec2{},
            image && pane.grid, image);
        if (image) {
            moveImage(canvas, pane.imageZoom, pane.imagePan);
            if (canvas.hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                pane.imageZoom = 1.f;
                pane.imagePan = {};
            }
        } else if (!compact) {
            if (!worldOverview(pane, canvas)) navigate(pane, canvas, live);
            auto* draw = ImGui::GetWindowDrawList();
            draw->PushClipRect(canvas.origin,{canvas.origin.x+canvas.size.x,canvas.origin.y+canvas.size.y},true);
            const auto point = [&](math::Vec2 location) {
                return ImVec2{canvas.origin.x+location.x*canvas.size.x/pane.frame.image.width,
                              canvas.origin.y+location.y*canvas.size.y/pane.frame.image.height};
            };
            for (const auto& line : pane.frame.lines)
                draw->AddLine(point(line.start),point(line.end),line.normal ? IM_COL32(105,237,191,200) : IM_COL32(209,229,238,155));
            for (const auto location : pane.frame.points) draw->AddCircleFilled(point(location),2.f,IM_COL32(255,197,113,220));
            draw->PopClipRect();
        }
        if (pane.texture) {
            if (image) ImGui::TextDisabled("%u × %u · %.0f%% · %lld ms",
                pane.frame.image.width,pane.frame.image.height,pane.imageZoom*100.f,static_cast<long long>(pane.frame.elapsed.count()));
            else if (remote) ImGui::TextDisabled("%u × %u · %lld ms capture",
                pane.frame.image.width,pane.frame.image.height,static_cast<long long>(pane.frame.elapsed.count()));
            else ImGui::TextDisabled("%zu vertices · %zu triangles · %zu materials / %zu textured · %lld ms",
                pane.frame.vertexCount,pane.frame.triangleCount,pane.frame.materials,pane.frame.textures,
                static_cast<long long>(pane.frame.elapsed.count()));
        } else ImGui::TextDisabled("Preparing preview…");
    }
    ImGui::EndChild();
}

}
