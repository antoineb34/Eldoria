#include "SceneryEditor.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <iostream>
#include <stdexcept>

#include "imgui.h"
#include "imgui_impl_opengl3.h"
#include "imgui_impl_sdl3.h"
#include "ImGuiTheme.h"

namespace eld::client {
namespace {
using eld::math::Vec3;
using eld::math::Vec4;
using eld::render::AlphaMode;
using eld::render::RenderMesh;
using eld::runtime::map::PlacementEditor;
using eld::world::CollisionBuilder;
using eld::world::TilePosition;

std::string lower(std::string text)
{
    for (char& character : text) {
        character = static_cast<char>(std::tolower(static_cast<unsigned char>(character)));
    }
    return text;
}

void quad(RenderMesh& mesh, const std::array<Vec3, 4>& corners, Vec4 color)
{
    const auto start = static_cast<std::uint32_t>(mesh.vertices.size());
    for (const auto& corner : corners) {
        mesh.vertices.push_back({corner, {0, 1, 0}, {}, color});
    }
    mesh.indices.insert(mesh.indices.end(), {start, start + 1, start + 2, start, start + 2, start + 3});
}

bool supportsEditorShape(unsigned shape)
{
    return shape <= 22 && shape != 8;
}

} // namespace

SceneryEditor::SceneryEditor(SDL_Window* window, SDL_GLContext context,
                             eld::runtime::map::PlacementRevisions workspace,
                             const eld::map::MapLoader& maps, const eld::location::LocationLoader& definitions,
                             eld::world::World& world, WorldScene& worldScene, eld::render::ModelManager& models,
                             eld::render::RenderScene& scene, const eld::world::TerrainOrigin& origin)
    : window_(window), workspace_(std::move(workspace)),
      placements_(maps, definitions, workspace_.identities(), workspace_.nextId()),
      definitions_(definitions), world_(world), worldScene_(worldScene), scene_(scene),
      origin_(origin), overlayModels_(models), revision_(workspace_.revision())
{
    for (const auto id : definitions.listIds()) {
        const auto definition = definitions.find(id);
        if (!definition || definition->models.empty()) {
            continue;
        }
        std::set<unsigned> shapes;
        for (const auto& model : definition->models) {
            const auto type = model.type.value_or(10);
            if (type == 4) {
                shapes.insert({4, 5, 6, 7});
            } else if (type == 10) {
                shapes.insert({10, 11});
            } else if (supportsEditorShape(type)) {
                shapes.insert(type);
            }
        }
        const auto& name = definition->name;
        for (const auto shape : shapes) {
            const auto label = (name.empty() || name == "null" ? "Unnamed scenery" : name) +
                ("  #" + std::to_string(id) + "  /  " + std::to_string(shape));
            catalog_.push_back({label, lower(label), id, static_cast<std::uint8_t>(shape)});
        }
    }
    for (const auto& entry : catalog_) {
        filteredCatalog_.push_back(&entry);
    }
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGui::GetIO().IniFilename = nullptr;
    eld::host::imgui::applyImGuiTheme();
    if (!ImGui_ImplSDL3_InitForOpenGL(window, context)) {
        ImGui::DestroyContext();
        throw std::runtime_error("Cannot initialize the editor input backend");
    }
    if (!ImGui_ImplOpenGL3_Init("#version 330")) {
        ImGui_ImplSDL3_Shutdown();
        ImGui::DestroyContext();
        throw std::runtime_error("Cannot initialize the editor rendering backend");
    }
}

SceneryEditor::~SceneryEditor()
{
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext();
}

bool SceneryEditor::capturesKeyboard() const
{
    return active_ && ImGui::GetIO().WantCaptureKeyboard;
}

void SceneryEditor::setPlaytestTiles(TilePosition player, TilePosition spawn)
{
    protectedTiles_ = {player, spawn};
}

std::optional<InterfacePoint> SceneryEditor::worldPixel(const CanvasTransform& canvas, const ClassicLayout& layout,
                                                        float x, float y) const
{
    if (!canvas.valid()) {
        return std::nullopt;
    }
    return canvas.viewportPixel(layout.world, canvas.windowToDrawable({x, y}));
}

void SceneryEditor::toggle()
{
    active_ = !active_;
    cancel();
    if (!active_) {
        worldScene_.setPlane(protectedTiles_.front().plane, world_, origin_, scene_);
    }
    status_ = active_ ? "Select scenery in the world view." : "";
}

void SceneryEditor::cancel()
{
    pending_.reset();
    candidate_.reset();
    candidateStatus_.clear();
    candidateValid_ = false;
    overlayDirty_ = true;
}

std::optional<SceneryEditor::Placement> SceneryEditor::selected() const
{
    return selection_ ? placements_.find(*selection_) : std::nullopt;
}

void SceneryEditor::startMove()
{
    if (const auto placement = selected()) {
        pending_ = PendingPlacement{placement, *placement};
        updateCandidate(pointer_);
        status_ = "Choose a destination tile and click to move.";
    }
}

void SceneryEditor::duplicate()
{
    if (const auto placement = selected()) {
        const auto next = placements_.create(placement->spawn.id, placement->spawn.type,
                                             PlacementEditor::anchor(*placement));
        auto copy = *placement;
        copy.id = next.id;
        pending_ = PendingPlacement{std::nullopt, copy};
        updateCandidate(pointer_);
        status_ = "Choose a destination tile and click to duplicate.";
    }
}

void SceneryEditor::rotate(int direction)
{
    const auto turn = [direction](Placement placement) {
        placement.spawn.rotation = static_cast<std::uint8_t>((placement.spawn.rotation + direction + 4) % 4);
        return placement;
    };
    if (pending_) {
        pending_->placement = turn(pending_->placement);
        updateCandidate(pointer_);
    } else if (const auto placement = selected()) {
        transact({placement, turn(*placement)});
    }
}

void SceneryEditor::eraseSelection()
{
    if (const auto placement = selected()) {
        transact({placement, std::nullopt});
    }
}

void SceneryEditor::publish(eld::runtime::map::PlacementUpdate update)
{
    worldScene_.publishPlacementUpdate(std::move(update), world_, origin_, scene_);
}

void SceneryEditor::transact(const PlacementChange& change)
{
    try {
        placements_.apply(change, world_, protectedTiles_, [this](auto update) { publish(std::move(update)); });
        selection_ = change.after ? std::optional{change.after->id} : std::nullopt;
        status_ = "Edit applied.";
        cancel();
    } catch (const std::exception& error) {
        status_ = error.what();
    }
}

void SceneryEditor::undo(bool redo)
{
    try {
        const auto publishUpdate = [this](auto update) { publish(std::move(update)); };
        if (redo) {
            placements_.redo(world_, protectedTiles_, publishUpdate);
        } else {
            placements_.undo(world_, protectedTiles_, publishUpdate);
        }
        status_ = redo ? "Edit redone." : "Edit undone.";
        cancel();
    } catch (const std::exception& error) {
        status_ = error.what();
    }
}

void SceneryEditor::save()
{
    try {
        revision_ = workspace_.save(placements_, world_, protectedTiles_.back());
        status_ = "Saved " + revision_ + ". Reopen with --revision " + revision_ + ".";
        std::cout << "scenery editor | " << status_ << '\n';
    } catch (const std::exception& error) {
        status_ = error.what();
        std::cerr << "scenery editor | save failed | " << status_ << '\n';
    }
}

bool SceneryEditor::input(const SDL_Event& event, const CanvasTransform& canvas, const ClassicLayout& layout)
{
    if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat && event.key.scancode == SDL_SCANCODE_F9) {
        toggle();
        return true;
    }
    if (!active_) {
        return false;
    }
    ImGui_ImplSDL3_ProcessEvent(&event);
    if (event.type == SDL_EVENT_WINDOW_FOCUS_LOST || event.type == SDL_EVENT_WINDOW_RESIZED ||
        event.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED) {
        cancel();
        return false;
    }
    if (event.type == SDL_EVENT_MOUSE_MOTION) {
        pointer_ = worldPixel(canvas, layout, event.motion.x, event.motion.y);
        pointerChanged_ = pending_.has_value();
        return pending_.has_value() || ImGui::GetIO().WantCaptureMouse;
    }
    if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN || event.type == SDL_EVENT_MOUSE_BUTTON_UP) {
        if (event.button.button != SDL_BUTTON_LEFT) {
            return ImGui::GetIO().WantCaptureMouse && event.type == SDL_EVENT_MOUSE_BUTTON_DOWN;
        }
        pointer_ = worldPixel(canvas, layout, event.button.x, event.button.y);
        if (event.type == SDL_EVENT_MOUSE_BUTTON_UP && pending_ && pending_->dragStart) {
            updateCandidate(pointer_);
            if (pointer_ && candidateValid_) {
                acceptCandidate();
            } else {
                cancel();
            }
            return true;
        }
        if (event.type == SDL_EVENT_MOUSE_BUTTON_UP || !pointer_ || ImGui::GetIO().WantCaptureMouse) {
            return true;
        }
        if (pending_) {
            updateCandidate(pointer_);
            acceptCandidate();
            return true;
        }
        const auto hit = worldScene_.pickScenery(scene_, pointer_->x, pointer_->y);
        const auto picked = hit ? placements_.placementAt(hit->regionId, hit->locationIndex) : std::nullopt;
        if (picked) {
            std::cout << "scenery editor | selected " << picked->spawn.id << " | region " << picked->region
                      << " | tile " << int{picked->spawn.x} << ',' << int{picked->spawn.y} << '\n';
        }
        if (picked && selection_ == picked->id) {
            if (const auto terrain = worldScene_.pickPlacementTerrain(scene_, origin_, pointer_->x, pointer_->y)) {
                const auto anchor = PlacementEditor::anchor(*picked);
                const auto* region = world_.region(picked->region);
                const auto resolved = placements_.preview(*picked, region->terrain);
                const int x = std::clamp(terrain->tile.x - anchor.x, 0, std::max(0, resolved.footprintWidth - 1));
                const int y = std::clamp(terrain->tile.y - anchor.y, 0, std::max(0, resolved.footprintLength - 1));
                pending_ = PendingPlacement{picked, *picked, -x, -y, pointer_};
            }
        } else {
            selection_ = picked ? std::optional{picked->id} : std::nullopt;
            overlayDirty_ = true;
        }
        return true;
    }
    if (event.type == SDL_EVENT_MOUSE_WHEEL) {
        return ImGui::GetIO().WantCaptureMouse;
    }
    if (event.type != SDL_EVENT_KEY_DOWN) {
        return false;
    }
    const auto key = event.key.scancode;
    if (key == SDL_SCANCODE_ESCAPE && pending_) {
        cancel();
        return true;
    }
    if (capturesKeyboard()) {
        return true;
    }
    if (event.key.repeat) {
        return false;
    }
    if (event.key.mod & SDL_KMOD_CTRL) {
        switch (key) {
        case SDL_SCANCODE_D: duplicate(); return true;
        case SDL_SCANCODE_S: save(); return true;
        case SDL_SCANCODE_Z: undo(bool(event.key.mod & SDL_KMOD_SHIFT)); return true;
        default: return false;
        }
    }
    switch (key) {
    case SDL_SCANCODE_G: startMove(); return true;
    case SDL_SCANCODE_LEFTBRACKET: rotate(-1); return true;
    case SDL_SCANCODE_RIGHTBRACKET: rotate(1); return true;
    case SDL_SCANCODE_DELETE: eraseSelection(); return true;
    case SDL_SCANCODE_I: case SDL_SCANCODE_J: case SDL_SCANCODE_K: case SDL_SCANCODE_L: return true;
    default: return false;
    }
}

void SceneryEditor::updateCandidate(std::optional<InterfacePoint> point)
{
    if (!pending_) {
        return;
    }
    if (point && pending_->dragStart &&
        std::hypot(point->x - pending_->dragStart->x, point->y - pending_->dragStart->y) < 4.0f) {
        candidateValid_ = false;
        candidate_.reset();
        overlayDirty_ = true;
        return;
    }
    const auto terrain = point ? worldScene_.pickPlacementTerrain(scene_, origin_, point->x, point->y) : std::nullopt;
    if (!terrain) {
        candidate_.reset();
        candidateValid_ = false;
        candidateStatus_ = "Point at a visible terrain tile.";
        overlayDirty_ = true;
        return;
    }
    const auto x = terrain->tile.x + pending_->offsetX;
    const auto y = terrain->tile.y + pending_->offsetY;
    const int layer = sourceLayer_ >= 0 ? sourceLayer_ : terrain->sourcePlane;
    try {
        const auto next = PlacementEditor::at(pending_->placement, {x, y, layer});
        if (candidate_ == next) {
            return;
        }
        candidate_ = next;
        overlayDirty_ = true;
        candidateValid_ = false;
        const auto* region = world_.region(next.region);
        if (!region) {
            candidateStatus_ = "Destination region is outside the loaded world.";
            return;
        }
        const auto& tile = region->terrain.tile({x, y, layer});
        if (tile.scenePlane != worldScene_.plane() || (!tile.surface.underlay && !tile.surface.overlay)) {
            candidateStatus_ = "No terrain on that source layer in the current view.";
            return;
        }
        const auto location = placements_.preview(next, region->terrain);
        candidateValid_ = true;
        candidateStatus_ = "Click or release to place.";
        CollisionBuilder::visit(location, [&](TilePosition tile) {
            const auto* target = world_.regionAt(tile);
            if (!target || std::ranges::find(protectedTiles_, tile) != protectedTiles_.end()) {
                candidateValid_ = false;
                candidateStatus_ = "Footprint crosses the loaded boundary or covers a protected tile.";
            } else if (candidateValid_ && target->collision.blocked(tile)) {
                candidateStatus_ = "Overlaps existing collision.";
            }
        }, [](TilePosition, int, int) {});
        if (candidateValid_ && location.footprintWidth * location.footprintLength > 1 &&
            (*std::ranges::max_element(location.groundHeights) - *std::ranges::min_element(location.groundHeights)) > 0.5f) {
            candidateStatus_ = "Steep site. Check that the model sits on the ground.";
        }
    } catch (const std::exception& error) {
        candidate_.reset();
        candidateValid_ = false;
        candidateStatus_ = error.what();
        overlayDirty_ = true;
    }
}

void SceneryEditor::acceptCandidate()
{
    if (pending_ && candidateValid_ && candidate_) {
        transact({pending_->before, candidate_});
    }
}

Vec3 SceneryEditor::surfacePoint(int x, int y, int plane, float u, float v) const
{
    const auto* region = world_.regionAt({x, y, 0});
    const float height = region ? region->terrain.heightAt({x, y, plane}, {u, v}) : 0.0f;
    return {x - origin_.x + u, height + 0.025f, origin_.y - y - v};
}

void SceneryEditor::appendFootprint(const eld::world::Location& location, int sourcePlane, const Vec4& color)
{
    eld::render::ModelResource resource;
    auto& mesh = resource.meshes.emplace_back();
    const auto shape = [&](TilePosition tile, float inset, Vec4 shade) {
        quad(mesh, {surfacePoint(tile.x, tile.y, sourcePlane, inset, inset),
                    surfacePoint(tile.x, tile.y, sourcePlane, 1 - inset, inset),
                    surfacePoint(tile.x, tile.y, sourcePlane, 1 - inset, 1 - inset),
                    surfacePoint(tile.x, tile.y, sourcePlane, inset, 1 - inset)}, shade);
    };
    for (int x = 0; x < std::max(1, location.footprintWidth); ++x) {
        for (int y = 0; y < std::max(1, location.footprintLength); ++y) {
            shape({location.tile.x + x, location.tile.y + y, location.tile.plane}, 0.055f, color);
        }
    }
    quad(mesh, {surfacePoint(location.tile.x, location.tile.y, sourcePlane, 0.06f, 0.06f),
                surfacePoint(location.tile.x, location.tile.y, sourcePlane, 0.25f, 0.06f),
                surfacePoint(location.tile.x, location.tile.y, sourcePlane, 0.25f, 0.25f),
                surfacePoint(location.tile.x, location.tile.y, sourcePlane, 0.06f, 0.25f)},
         {1, 0.94f, 0.68f, 0.95f});
    if (showCollision_) {
        constexpr Vec4 red{1, 0.22f, 0.15f, 0.72f};
        CollisionBuilder::visit(location, [&](TilePosition tile) { shape(tile, 0.19f, red); },
            [&](TilePosition tile, int dx, int dy) {
                const float u = 0.5f + dx * 0.46f;
                const float v = 0.5f + dy * 0.46f;
                const float halfWidth = dx == 0 ? 0.43f : 0.035f;
                const float halfLength = dy == 0 ? 0.43f : 0.035f;
                quad(mesh, {surfacePoint(tile.x, tile.y, sourcePlane, u - halfWidth, v - halfLength),
                            surfacePoint(tile.x, tile.y, sourcePlane, u + halfWidth, v - halfLength),
                            surfacePoint(tile.x, tile.y, sourcePlane, u + halfWidth, v + halfLength),
                            surfacePoint(tile.x, tile.y, sourcePlane, u - halfWidth, v + halfLength)}, red);
            });
    }
    resource.materials.push_back({.alphaMode = AlphaMode::Blended, .doubleSided = true, .unlit = true});
    mesh.sections.push_back({0, static_cast<std::uint32_t>(mesh.indices.size()), 0});
    overlays_.push_back({.model = overlayModels_.create(std::move(resource)), .transform = {}, .overlay = true});
}

void SceneryEditor::rebuildOverlays()
{
    overlays_.clear();
    overlayModels_.clear();
    if (!active_) {
        return;
    }
    auto placement = candidate_ ? candidate_ : selected();
    if (!placement) {
        return;
    }
    const auto* region = world_.region(placement->region);
    if (!region) {
        return;
    }
    const auto location = placements_.preview(*placement, region->terrain);
    if (location.tile.plane != worldScene_.plane()) {
        return;
    }
    const bool ghost = candidate_.has_value();
    const auto highlight = ghost
        ? (candidateValid_ ? Vec4{0.32f, 1, 0.68f, 0.72f} : Vec4{1, 0.25f, 0.2f, 0.72f})
        : Vec4{1, 0.84f, 0.38f, 1};
    auto objects = worldScene_.placementOverlay(location, origin_, overlayModels_, highlight, ghost);
    if (ghost && objects.empty()) {
        candidateValid_ = false;
        candidateStatus_ = "This shape has no rendered model on the current layer.";
    }
    appendFootprint(location, placement->spawn.plane, {highlight.x, highlight.y, highlight.z, 0.42f});
    overlays_.insert(overlays_.end(), objects.begin(), objects.end());
}

void SceneryEditor::update()
{
    if (pointerChanged_) {
        pointerChanged_ = false;
        updateCandidate(pointer_);
    }
    if (overlayDirty_) {
        overlayDirty_ = false;
        rebuildOverlays();
    }
}

void SceneryEditor::draw(const CanvasTransform& canvas, const ClassicLayout& layout)
{
    if (!active_) {
        return;
    }
    ImGui_ImplOpenGL3_NewFrame();
    ImGui_ImplSDL3_NewFrame();
    ImGui::NewFrame();
    int width = 0;
    int height = 0;
    SDL_GetWindowSize(window_, &width, &height);
    const float sx = static_cast<float>(width) / canvas.drawableWidth();
    const float sy = static_cast<float>(height) / canvas.drawableHeight();
    const auto panel = canvas.drawable({layout.sidebar.x - 14, 6, 218, 491});
    ImGui::SetNextWindowPos({panel.x * sx, panel.y * sy});
    ImGui::SetNextWindowSize({panel.width * sx, panel.height * sy});
    if (ImGui::Begin("Scenery Editor", nullptr, ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize |
                                               ImGuiWindowFlags_NoCollapse)) {
        if (ImGui::Button("Play (F9)")) { toggle(); }
        ImGui::SameLine();
        if (ImGui::Button("Save")) { save(); }
        ImGui::TextUnformatted(revision_.empty() ? "Base workspace" : revision_.c_str());
        ImGui::Separator();
        if (const auto placement = selected()) {
            const auto anchor = PlacementEditor::anchor(*placement);
            const auto definition = definitions_.find(placement->spawn.id);
            ImGui::TextWrapped("%s #%u", definition ? definition->name.c_str() : "Scenery", placement->spawn.id);
            ImGui::Text("Tile %d, %d   Layer %d", anchor.x, anchor.y, anchor.sourcePlane);
            ImGui::Text("Shape %u   Turn %u", placement->spawn.type, placement->spawn.rotation);
            if (ImGui::Button("Move")) { startMove(); }
            ImGui::SameLine();
            if (ImGui::Button("Duplicate")) { duplicate(); }
            if (ImGui::Button("Turn left")) { rotate(-1); }
            ImGui::SameLine();
            if (ImGui::Button("Turn right")) { rotate(1); }
            if (ImGui::Button("Delete")) { eraseSelection(); }
        } else {
            ImGui::TextUnformatted("Click scenery to select it.");
        }
        ImGui::BeginDisabled(!placements_.canUndo());
        if (ImGui::Button("Undo")) { undo(false); }
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(!placements_.canRedo());
        if (ImGui::Button("Redo")) { undo(true); }
        ImGui::EndDisabled();
        if (ImGui::Checkbox("Show collision", &showCollision_)) { overlayDirty_ = true; }
        int plane = worldScene_.plane();
        ImGui::SetNextItemWidth(90);
        if (ImGui::Combo("View plane", &plane, "0\0" "1\0" "2\0" "3\0")) {
            cancel();
            worldScene_.setPlane(plane, world_, origin_, scene_);
        }
        int source = sourceLayer_ + 1;
        ImGui::SetNextItemWidth(90);
        if (ImGui::Combo("Source layer", &source, "Auto\0" "0\0" "1\0" "2\0" "3\0")) {
            sourceLayer_ = source - 1;
            updateCandidate(pointer_);
        }
        ImGui::Separator();
        ImGui::SetNextItemWidth(-1);
        if (ImGui::InputTextWithHint("##assets", "Search name or ID", search_.data(), search_.size())) {
            const auto query = lower(search_.data());
            filteredCatalog_.clear();
            for (const auto& entry : catalog_) {
                if (entry.search.find(query) != std::string::npos) {
                    filteredCatalog_.push_back(&entry);
                }
            }
        }
        ImGui::TextWrapped("%s", candidateStatus_.empty() ? status_.c_str() : candidateStatus_.c_str());
        if (ImGui::BeginChild("Scenery assets", {0, 0}, ImGuiChildFlags_Borders)) {
            ImGuiListClipper clipper;
            clipper.Begin(static_cast<int>(filteredCatalog_.size()));
            while (clipper.Step()) {
                for (int index = clipper.DisplayStart; index < clipper.DisplayEnd; ++index) {
                    const auto& entry = *filteredCatalog_[index];
                    if (ImGui::Selectable(entry.label.c_str())) {
                        const auto anchor = protectedTiles_.front();
                        pending_ = PendingPlacement{std::nullopt, placements_.create(entry.definition, entry.shape,
                            {anchor.x, anchor.y, sourceLayer_ >= 0 ? sourceLayer_ : worldScene_.plane()})};
                        candidate_.reset();
                        updateCandidate(pointer_);
                        status_ = "Click a terrain tile to place the asset.";
                    }
                }
            }
        }
        ImGui::EndChild();
    }
    ImGui::End();
    ImGui::Render();
    ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
}

} // namespace eld::client
