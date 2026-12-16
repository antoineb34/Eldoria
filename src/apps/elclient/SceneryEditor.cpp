#include "SceneryEditor.h"

#include "world/collision/CollisionBuilder.h"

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
using eld::forge::WorldSession;
using eld::forge::TerrainBrushOperation;
using eld::forge::TerrainFalloff;
using eld::forge::TerrainFinding;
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

Vec4 floorColor(const eld::floor::FloorDefinition& floor, float alpha)
{
    const auto rgb = floor.rgb.value_or(0x808080u);
    return {float((rgb >> 16) & 255u) / 255.0f, float((rgb >> 8) & 255u) / 255.0f,
            float(rgb & 255u) / 255.0f, alpha};
}

bool supportsEditorShape(unsigned shape)
{
    return shape <= 22 && shape != 8;
}

} // namespace

SceneryEditor::SceneryEditor(SDL_Window* window, SDL_GLContext context,
                             eld::forge::WorldRevisions workspace,
                             const eld::assets::region::RegionStore& maps, const eld::location::LocationStore& definitions,
                             eld::world::World& world, WorldScene& worldScene,
                             eld::render::RenderScene& scene, const eld::world::TerrainOrigin& origin,
                             const eld::floor::FloorStore& floors)
    : window_(window), workspace_(std::move(workspace)),
      placements_(maps, definitions, workspace_.identities(), workspace_.nextId(),
                  workspace_.groups(), workspace_.nextGroupId()),
      floors_(floors), definitions_(definitions), world_(world), worldScene_(worldScene), scene_(scene),
      origin_(origin), revision_(workspace_.revision())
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

void SceneryEditor::setActive(bool active)
{
    if (active == active_) {
        return;
    }
    active_ = active;
    cancel();
    if (!active_) {
        worldScene_.setPlane(protectedTiles_.front().plane, world_, origin_, scene_);
    }
    status_ = "";
    if (active_) {
        status_ = terrainMode_ ? "Drag on terrain to make a stroke." : "Select scenery in the world view.";
    }
}

void SceneryEditor::cancel()
{
    pending_.reset();
    terrainGesture_.cancel();
    terrainPreview_.reset();
    terrainPreviewDirty_ = false;
    pointerChanged_ = false;
    candidate_.reset();
    candidateTarget_.reset();
    candidateStatus_.clear();
    candidateValid_ = false;
    overlayDirty_ = true;
}

std::optional<SceneryEditor::Placement> SceneryEditor::selected() const
{
    for (const auto id : selection_) {
        if (auto placement = placements_.find(id)) {
            return placement;
        }
    }
    return std::nullopt;
}

std::vector<SceneryEditor::PlacementId> SceneryEditor::selectedIds() const
{
    auto result = selection_;
    std::erase_if(result, [&](PlacementId id) { return !placements_.find(id); });
    return result;
}

const SceneryEditor::PlacementGroup* SceneryEditor::selectedGroup() const
{
    const auto ids = selectedIds();
    const auto* group = ids.empty() ? nullptr : placements_.groupFor(ids.front());
    if (group && ids.size() == group->members.size() && std::ranges::is_permutation(ids, group->members)) {
        return group;
    }
    return nullptr;
}

std::optional<SceneryEditor::LayerPosition> SceneryEditor::selectionPivot() const
{
    if (const auto* group = selectedGroup()) {
        return group->pivot;
    }
    if (const auto placement = selected()) {
        return WorldSession::anchor(*placement);
    }
    return std::nullopt;
}

void SceneryEditor::select(const std::optional<Placement>& picked, bool additive, bool individual)
{
    if (!picked) {
        if (!additive) {
            selection_.clear();
        }
        overlayDirty_ = true;
        return;
    }
    const auto* group = individual ? nullptr : placements_.groupFor(picked->id);
    const std::vector<PlacementId> unit = group ? group->members : std::vector{picked->id};
    if (!additive) {
        selection_ = unit;
    } else if (std::ranges::all_of(unit, [&](PlacementId id) {
                   return std::ranges::find(selection_, id) != selection_.end();
               })) {
        std::erase_if(selection_, [&](PlacementId id) { return std::ranges::find(unit, id) != unit.end(); });
    } else {
        for (const auto id : unit) {
            if (std::ranges::find(selection_, id) == selection_.end()) {
                selection_.push_back(id);
            }
        }
    }
    overlayDirty_ = true;
}

void SceneryEditor::makeGroup()
{
    const auto ids = selectedIds();
    if (ids.size() < 2) {
        status_ = "Shift-click at least two placements.";
        return;
    }
    if (std::ranges::any_of(ids, [this](PlacementId id) { return placements_.groupFor(id); })) {
        status_ = "Ungroup existing members before making a new group.";
        return;
    }
    const auto initial = *selected();
    const auto definition = definitions_.find(initial.spawn.definitionId);
    auto name = definition && definition->name != "null" ? definition->name : std::string{"Scenery"};
    name = name.substr(0, 48) + " group";
    auto group = placements_.makeGroup(std::move(name), WorldSession::anchor(initial), ids);
    transact({{}, {{std::nullopt, std::move(group)}}});
}

void SceneryEditor::ungroup()
{
    if (const auto* group = selectedGroup()) {
        transact({{}, {{*group, std::nullopt}}});
    }
}

void SceneryEditor::choosePivot()
{
    if (const auto* group = selectedGroup()) {
        cancel();
        pending_ = PendingPlacement{.action = PendingPlacement::Action::Pivot, .pivot = group->pivot};
        status_ = "Click a terrain tile to set the group pivot.";
    }
}

void SceneryEditor::startMove()
{
    if (const auto pivot = selectionPivot()) {
        cancel();
        pending_ = PendingPlacement{.pivot = *pivot};
        updateCandidate(pointer_);
        status_ = "Choose a destination tile and click to move.";
    }
}

void SceneryEditor::duplicate()
{
    if (const auto pivot = selectionPivot()) {
        cancel();
        pending_ = PendingPlacement{.action = PendingPlacement::Action::Duplicate, .pivot = *pivot};
        updateCandidate(pointer_);
        status_ = "Choose a destination tile and click to duplicate.";
    }
}

void SceneryEditor::rotate(int direction)
{
    if (pending_) {
        if (pending_->action != PendingPlacement::Action::Pivot) {
            pending_->turns = (pending_->turns + direction + 4) % 4;
            candidateTarget_.reset();
            updateCandidate(pointer_);
        }
    } else if (const auto pivot = selectionPivot()) {
        try {
            auto edit = placements_.transform(selectedIds(), *pivot, *pivot, direction, false);
            if (validateCandidate(edit)) {
                transact(std::move(edit));
            } else {
                status_ = candidateStatus_;
                candidateStatus_.clear();
            }
        } catch (const std::exception& error) {
            status_ = error.what();
        }
    }
}

void SceneryEditor::eraseSelection()
{
    PlacementEdit edit;
    for (const auto id : selectedIds()) {
        edit.placements.push_back({placements_.find(id), std::nullopt});
    }
    if (!edit.placements.empty()) {
        transact(std::move(edit));
    }
}

void SceneryEditor::publish(eld::forge::PlacementUpdate update)
{
    worldScene_.publishPlacementUpdate(std::move(update), world_, origin_, scene_);
}

void SceneryEditor::applyPlacementEdit(PlacementEdit edit)
{
    placements_.applyEdit(std::move(edit), world_, protectedTiles_, [this](auto update) {
        publish(std::move(update));
    });
    cancel();
}

std::string SceneryEditor::applyScenery(PlacementEdit edit)
{
    if (!validateCandidate(edit)) {
        throw std::invalid_argument(candidateStatus_);
    }
    auto message = candidateStatus_;
    applyPlacementEdit(std::move(edit));
    return message;
}

void SceneryEditor::transact(PlacementEdit edit)
{
    try {
        const bool updatesPlacements = !edit.placements.empty();
        std::vector<PlacementId> result;
        for (const auto& change : edit.placements) {
            if (change.after) {
                result.push_back(change.after->id);
            }
        }
        const bool grouped = !edit.groups.empty() || edit.placements.size() > 1;
        applyPlacementEdit(std::move(edit));
        if (updatesPlacements && !result.empty()) {
            selection_ = std::move(result);
        }
        status_ = grouped ? "Group edit applied." : "Edit applied.";
        if (grouped) {
            std::cout << "scenery editor | " << status_ << '\n';
        }
    } catch (const std::exception& error) {
        candidateStatus_.clear();
        status_ = error.what();
    }
}

void SceneryEditor::stepHistory(bool redo)
{
    const auto publishUpdate = [this](auto update) { publish(std::move(update)); };
    if (redo) {
        placements_.redo(world_, protectedTiles_, publishUpdate);
    } else {
        placements_.undo(world_, protectedTiles_, publishUpdate);
    }
    cancel();
}

void SceneryEditor::undo(bool redo)
{
    try {
        stepHistory(redo);
        status_ = redo ? "Edit redone." : "Edit undone.";
    } catch (const std::exception& error) {
        status_ = error.what();
    }
}

std::string SceneryEditor::saveRevision()
{
    revision_ = workspace_.save(placements_, world_, protectedTiles_.back());
    return revision_;
}

void SceneryEditor::save()
{
    try {
        saveRevision();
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
        if (terrainMode_ && terrainGesture_.stroke()) {
            if (!pointer_ || ImGui::GetIO().WantCaptureMouse) {
                terrainGesture_.suspend();
                pointer_.reset();
            }
            pointerChanged_ = true;
            return true;
        }
        pointerChanged_ = pending_.has_value();
        return pending_.has_value() || ImGui::GetIO().WantCaptureMouse;
    }
    if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN || event.type == SDL_EVENT_MOUSE_BUTTON_UP) {
        if (event.button.button == SDL_BUTTON_RIGHT) {
            return true;
        }
        if (event.button.button != SDL_BUTTON_LEFT) {
            return ImGui::GetIO().WantCaptureMouse && event.type == SDL_EVENT_MOUSE_BUTTON_DOWN;
        }
        pointer_ = worldPixel(canvas, layout, event.button.x, event.button.y);
        if (terrainMode_) {
            if (event.type == SDL_EVENT_MOUSE_BUTTON_UP) {
                releaseTerrain(ImGui::GetIO().WantCaptureMouse ? std::nullopt : pointer_);
            } else if (pointer_ && !ImGui::GetIO().WantCaptureMouse) {
                pressTerrain(*pointer_);
            }
            return true;
        }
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
            std::cout << "scenery editor | selected " << picked->spawn.definitionId << " | region " << picked->region
                      << " | tile " << int{picked->spawn.position.x} << ',' << int{picked->spawn.position.y} << '\n';
        }
        const auto modifiers = SDL_GetModState();
        const bool additive = modifiers & SDL_KMOD_SHIFT;
        const bool individual = modifiers & SDL_KMOD_ALT;
        if (picked && !additive && !individual && std::ranges::find(selection_, picked->id) != selection_.end()) {
            if (const auto terrain = worldScene_.pickPlacementTerrain(scene_, origin_, pointer_->x, pointer_->y)) {
                const auto anchor = WorldSession::anchor(*picked);
                const auto pivot = *selectionPivot();
                const auto* region = world_.region(picked->region);
                const auto resolved = placements_.preview(*picked, *region);
                const int x = std::clamp(terrain->tile.x - anchor.x, 0, std::max(0, resolved.footprintWidth - 1));
                const int y = std::clamp(terrain->tile.y - anchor.y, 0, std::max(0, resolved.footprintLength - 1));
                pending_ = PendingPlacement{.pivot = pivot, .offsetX = pivot.x - anchor.x - x,
                                            .offsetY = pivot.y - anchor.y - y, .dragStart = pointer_};
            }
        } else {
            select(picked, additive, individual);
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
    switch (key) {
    case SDL_SCANCODE_ESCAPE:
        if (pending_ || terrainGesture_.stroke()) {
            cancel();
        }
        return true;
    case SDL_SCANCODE_I:
    case SDL_SCANCODE_J:
    case SDL_SCANCODE_K:
    case SDL_SCANCODE_L:
        return true;
    default:
        break;
    }
    if (capturesKeyboard()) {
        return true;
    }
    if (event.key.repeat) {
        return false;
    }
    if (terrainMode_) {
        if (event.key.mod & SDL_KMOD_CTRL) {
            if (key == SDL_SCANCODE_S) {
                save();
            }
            if (key == SDL_SCANCODE_Z) {
                undo(bool(event.key.mod & SDL_KMOD_SHIFT));
            }
        }
        return key != SDL_SCANCODE_F6 && key != SDL_SCANCODE_F7 && key != SDL_SCANCODE_F8 &&
            key != SDL_SCANCODE_C;
    }
    if (event.key.mod & SDL_KMOD_CTRL) {
        switch (key) {
        case SDL_SCANCODE_D: duplicate(); return true;
        case SDL_SCANCODE_G:
            if (event.key.mod & SDL_KMOD_SHIFT) {
                ungroup();
            } else {
                makeGroup();
            }
            return true;
        case SDL_SCANCODE_S: save(); return true;
        case SDL_SCANCODE_Z: undo(bool(event.key.mod & SDL_KMOD_SHIFT)); return true;
        default: return false;
        }
    }
    switch (key) {
    case SDL_SCANCODE_G: startMove(); return true;
    case SDL_SCANCODE_P: choosePivot(); return true;
    case SDL_SCANCODE_LEFTBRACKET: rotate(-1); return true;
    case SDL_SCANCODE_RIGHTBRACKET: rotate(1); return true;
    case SDL_SCANCODE_DELETE: eraseSelection(); return true;
    default: return false;
    }
}

void SceneryEditor::pressTerrain(InterfacePoint point)
{
    const auto hit = worldScene_.pickPlacementTerrain(scene_, origin_, point.x, point.y);
    if (!hit || (sourceLayer_ >= 0 && hit->sourcePlane != sourceLayer_)) {
        status_ = "Pick terrain on the active source layer.";
        return;
    }
    auto settings = brush_;
    if (settings.operation == TerrainBrushOperation::Flatten) {
        const auto* region = world_.regionAt(hit->tile);
        if (!region) {
            return;
        }
        const auto corners = region->cornerHeights({hit->tile.x, hit->tile.y, hit->sourcePlane});
        settings.flattenTicks = static_cast<int>(std::lround(corners.southwest * 16.0f));
    }
    terrainGesture_.begin(placements_.generation(), hit->sourcePlane, settings,
                         {hit->worldPosition.x, hit->worldPosition.y});
    terrainPreviewDirty_ = true;
}

void SceneryEditor::moveTerrain(std::optional<InterfacePoint> point)
{
    const auto& stroke = terrainGesture_.stroke();
    if (!stroke) {
        return;
    }
    const auto hit = point ? worldScene_.pickPlacementTerrain(scene_, origin_, point->x, point->y) : std::nullopt;
    if (!hit || hit->sourcePlane != stroke->sourcePlane) {
        terrainGesture_.suspend();
        return;
    }
    const auto count = stroke->dabs.size();
    terrainGesture_.move({hit->worldPosition.x, hit->worldPosition.y});
    terrainPreviewDirty_ = terrainPreviewDirty_ || count != stroke->dabs.size();
}

eld::forge::TerrainPreview SceneryEditor::previewStroke(const eld::forge::TerrainStroke& stroke) const
{
    const auto checkFloor = [this](std::optional<std::uint8_t> id, unsigned limit) {
        if (id && *id != 0 && (*id > limit || !floors_.contains(*id - 1))) {
            throw std::invalid_argument("The raw floor ID is outside the editor catalog");
        }
    };
    if (stroke.brush.operation == TerrainBrushOperation::Paint) {
        checkFloor(stroke.brush.paint.underlay, 174);
        checkFloor(stroke.brush.paint.overlay, 255);
    }
    return placements_.previewTerrain(stroke, world_, protectedTiles_);
}

void SceneryEditor::applyStroke(eld::forge::TerrainPreview preview)
{
    placements_.applyTerrain(std::move(preview), world_, protectedTiles_,
                             [this](auto regions) { publish(std::move(regions)); });
    cancel();
}

void SceneryEditor::previewTerrain()
{
    if (!terrainGesture_.stroke()) {
        return;
    }
    try {
        terrainPreview_ = previewStroke(*terrainGesture_.stroke());
        status_ = "Release to apply the stroke.";
        const auto blocker = std::ranges::find_if(terrainPreview_->findings, [](const TerrainFinding& finding) {
            return finding.kind == TerrainFinding::Kind::Error;
        });
        if (blocker != terrainPreview_->findings.end()) {
            status_ = blocker->message;
        } else if (!terrainPreview_->findings.empty()) {
            status_ = terrainPreview_->findings.front().message;
        }
    } catch (const std::exception& error) {
        terrainPreview_.reset();
        status_ = error.what();
    }
    terrainPreviewDirty_ = false;
    overlayDirty_ = true;
}

void SceneryEditor::releaseTerrain(std::optional<InterfacePoint> point)
{
    if (!terrainGesture_.stroke()) {
        return;
    }
    if (!point) {
        cancel();
        status_ = "Terrain stroke cancelled.";
        return;
    }
    moveTerrain(point);
    if (terrainPreviewDirty_) {
        previewTerrain();
    }
    if (terrainPreview_) {
        try {
            const bool changed = !terrainPreview_->edit.empty();
            applyStroke(std::move(*terrainPreview_));
            status_ = changed ? "Terrain stroke applied." : "Stroke made no changes.";
        } catch (const std::exception& error) {
            status_ = error.what();
        }
    }
    cancel();
}

void SceneryEditor::appendTerrainPreview()
{
    if (!terrainPreview_) {
        return;
    }
    eld::render::RenderModel resource;
    auto& mesh = resource.meshes.emplace_back();
    constexpr Vec4 raise{0.36f, 0.92f, 0.66f, 0.78f};
    constexpr Vec4 lower{0.33f, 0.69f, 1, 0.78f};
    constexpr Vec4 cell{0.60f, 0.75f, 0.90f, 0.48f};
    constexpr Vec4 steep{1, 0.75f, 0.24f, 0.62f};
    constexpr Vec4 danger{1, 0.30f, 0.15f, 0.78f};
    const auto visible = [&](LayerPosition layer) {
        const auto* region = world_.regionAt({layer.x, layer.y, 0});
        return region && region->contains(layer)
            && region->tile(layer).scenePlane == worldScene_.plane();
    };
    for (const auto& corner : terrainPreview_->edit.corners) {
        const auto& p = corner.position;
        if (!visible(p) && !visible({p.x - 1, p.y, p.sourcePlane}) &&
            !visible({p.x, p.y - 1, p.sourcePlane}) && !visible({p.x - 1, p.y - 1, p.sourcePlane})) {
            continue;
        }
        const float y = std::max(corner.afterTicks, corner.beforeTicks) / 16.0f + 0.065f;
        const Vec3 center{float(p.x - origin_.x), y, float(origin_.y - p.y)};
        constexpr float r = 0.18f;
        quad(mesh, {center + Vec3{-r, 0, -r}, center + Vec3{r, 0, -r},
                    center + Vec3{r, 0, r}, center + Vec3{-r, 0, r}},
             corner.afterTicks > corner.beforeTicks ? raise : lower);
    }
    const auto markTile = [&](LayerPosition p, Vec4 color) {
        if (!visible(p)) {
            return;
        }
        quad(mesh, {surfacePoint(p.x, p.y, p.sourcePlane, 0.08f, 0.08f),
                    surfacePoint(p.x, p.y, p.sourcePlane, 0.92f, 0.08f),
                    surfacePoint(p.x, p.y, p.sourcePlane, 0.92f, 0.92f),
                    surfacePoint(p.x, p.y, p.sourcePlane, 0.08f, 0.92f)}, color);
    };
    for (const auto& change : terrainPreview_->edit.cells) {
        const auto materialChanged = change.before.underlay != change.after.underlay
            || change.before.overlay != change.after.overlay || change.before.shape != change.after.shape
            || change.before.turn != change.after.turn;
        const auto rawId = change.after.overlay ? change.after.overlay : change.after.underlay;
        markTile(change.position, materialChanged && rawId && floors_.contains(rawId - 1)
            ? floorColor(*floors_.read(rawId - 1), 0.55f) : cell);
    }
    for (const auto& grade : terrainPreview_->steep) {
        markTile(grade.position, steep);
    }
    for (const auto& finding : terrainPreview_->findings) {
        if (finding.kind == TerrainFinding::Kind::Error) {
            markTile(finding.position, danger);
        }
    }
    if (showCollision_ && terrainGesture_.stroke()) {
        const auto collisionSurface = [&](TilePosition tile) -> std::optional<LayerPosition> {
            const auto* region = world_.regionAt(tile);
            if (!region || tile.plane != worldScene_.plane()) {
                return std::nullopt;
            }
            const auto& terrain = *region;
            for (int plane = static_cast<int>(eld::world::Region::PlaneCount) - 1; plane >= 0; --plane) {
                const LayerPosition layer{tile.x, tile.y, plane};
                if (terrain.tile(layer).scenePlane == tile.plane) {
                    return layer;
                }
            }
            return std::nullopt;
        };
        for (const auto& tile : terrainPreview_->blocked) {
            if (const auto surface = collisionSurface(tile)) {
                markTile(*surface, danger);
            }
        }
        for (const auto& edge : terrainPreview_->blockedEdges) {
            const auto a = collisionSurface(edge.from);
            const auto b = collisionSurface(edge.to);
            if (!a || !b) {
                continue;
            }
            const auto from = surfacePoint(a->x, a->y, a->sourcePlane, 0.5f, 0.5f);
            const auto to = surfacePoint(b->x, b->y, b->sourcePlane, 0.5f, 0.5f);
            const auto axis = to - from;
            const auto center = (from + to) * 0.5f;
            const Vec3 across{axis.z * 0.42f, 0, -axis.x * 0.42f};
            const Vec3 thickness{axis.x * 0.05f, 0, axis.z * 0.05f};
            quad(mesh, {center - across - thickness, center + across - thickness,
                        center + across + thickness, center - across + thickness}, danger);
        }
    }
    if (!mesh.indices.empty()) {
        resource.materials.push_back({.alphaMode = AlphaMode::Blended, .doubleSided = true, .unlit = true});
        mesh.sections.push_back({0, static_cast<std::uint32_t>(mesh.indices.size()), 0});
        overlays_.push_back({.model = eld::render::RenderModel::create(std::move(resource)), .transform = {}, .overlay = true});
    }
}

void SceneryEditor::paintSwatch(const char* label, std::optional<std::uint8_t>& floor, unsigned limit)
{
    const std::string value = floor ? std::to_string(*floor) : "Keep";
    ImGui::SetNextItemWidth(110);
    if (!ImGui::BeginCombo(label, value.c_str())) {
        return;
    }
    if (ImGui::Selectable("Keep existing", !floor)) { floor.reset(); }
    if (ImGui::Selectable("Clear", floor == 0)) { floor = 0; }
    for (const auto id : floors_.listIds()) {
        if (unsigned{id} >= limit) {
            continue;
        }
        const auto definitionOwner = floors_.read(id);
        const auto& definition = *definitionOwner;
        const auto color = floorColor(definition, 1);
        ImGui::PushID(static_cast<int>(id));
        ImGui::ColorButton("##swatch", {color.x, color.y, color.z, color.w}, ImGuiColorEditFlags_NoTooltip, {14, 14});
        ImGui::SameLine();
        const auto caption = std::to_string(id + 1) + " " + definition.name;
        if (ImGui::Selectable(caption.c_str(), floor == id + 1)) {
            floor = static_cast<std::uint8_t>(id + 1);
        }
        ImGui::PopID();
    }
    ImGui::EndCombo();
}

void SceneryEditor::drawTerrainControls()
{
    constexpr std::array operations{TerrainBrushOperation::Raise, TerrainBrushOperation::Lower,
        TerrainBrushOperation::Flatten, TerrainBrushOperation::Smooth, TerrainBrushOperation::Paint,
        TerrainBrushOperation::SetSolid};
    const auto selected = std::ranges::find(operations, brush_.operation);
    auto operation = selected == operations.end() ? 0 : static_cast<int>(selected - operations.begin());
    ImGui::SetNextItemWidth(110);
    if (ImGui::Combo("Brush", &operation, "Raise\0Lower\0Flatten\0Smooth\0Paint\0Collision\0")) {
        cancel();
        brush_.operation = operations[operation];
    }
    ImGui::SetNextItemWidth(110);
    float radius = static_cast<float>(brush_.radius);
    if (ImGui::SliderFloat("Radius", &radius, 0.5f, 12.0f, "%.1f")) { brush_.radius = radius; }
    if (brush_.operation == TerrainBrushOperation::Paint) {
        paintSwatch("Underlay", brush_.paint.underlay, 174);
        paintSwatch("Overlay", brush_.paint.overlay, 255);
        int shape = brush_.paint.shape ? int{*brush_.paint.shape} + 1 : 0;
        ImGui::SetNextItemWidth(110);
        if (ImGui::Combo("Shape", &shape, "Keep\0" "0\0" "1\0" "2\0" "3\0" "4\0" "5\0"
                                         "6\0" "7\0" "8\0" "9\0" "10\0" "11\0")) {
            brush_.paint.shape = shape ? std::optional{static_cast<std::uint8_t>(shape - 1)} : std::nullopt;
        }
        int turn = brush_.paint.turn ? static_cast<int>(*brush_.paint.turn) + 1 : 0;
        ImGui::SetNextItemWidth(110);
        if (ImGui::Combo("Turn", &turn, "Keep\0" "0\0" "1\0" "2\0" "3\0")) {
            brush_.paint.turn = turn ? std::optional{static_cast<eld::world::QuarterTurn>(turn - 1)} : std::nullopt;
        }
    } else if (brush_.operation == TerrainBrushOperation::SetSolid) {
        ImGui::Checkbox("Block walking", &brush_.solid);
    } else {
        float strength = static_cast<float>(brush_.strength);
        ImGui::SetNextItemWidth(110);
        if (ImGui::SliderFloat("Strength", &strength, 0.0625f, 1.0f, "%.3f")) { brush_.strength = strength; }
        int falloff = static_cast<int>(brush_.falloff);
        ImGui::SetNextItemWidth(110);
        if (ImGui::Combo("Falloff", &falloff, "Constant\0Linear\0Smooth\0")) {
            brush_.falloff = static_cast<TerrainFalloff>(falloff);
        }
    }
    if (terrainPreview_) {
        ImGui::Text("%zu corners, %zu tiles", terrainPreview_->edit.corners.size(), terrainPreview_->edit.cells.size());
        if (!terrainPreview_->edit.corners.empty()) {
            const auto& corner = terrainPreview_->edit.corners.front();
            ImGui::Text("Z %d to %d (1/16)", corner.beforeTicks, corner.afterTicks);
        }
        if (!terrainPreview_->steep.empty()) {
            ImGui::TextColored({1, 0.75f, 0.24f, 1}, "%zu steep tiles", terrainPreview_->steep.size());
        }
    }
    ImGui::TextWrapped("%s", status_.c_str());
}

bool SceneryEditor::validateCandidate(const PlacementEdit& edit)
{
    candidateStatus_ = "Click or release to place.";
    bool valid = true;
    for (const auto& change : edit.placements) {
        if (!change.after) {
            continue;
        }
        const auto& placement = *change.after;
        const auto* region = world_.region(placement.region);
        if (!region) {
            candidateStatus_ = "A destination region is outside the loaded world.";
            return false;
        }
        const auto anchor = WorldSession::anchor(placement);
        const auto& tile = region->tile(anchor);
        if ((!tile.surface.underlay && !tile.surface.overlay) ||
            (edit.placements.size() == 1 && tile.scenePlane != worldScene_.plane())) {
            candidateStatus_ = "A destination has no usable terrain on its source layer.";
            return false;
        }
        const auto location = placements_.preview(placement, *region);
        CollisionBuilder::visit(location, [&](TilePosition blocked) {
            const auto* target = world_.regionAt(blocked);
            if (!target || std::ranges::find(protectedTiles_, blocked) != protectedTiles_.end()) {
                valid = false;
                candidateStatus_ = "A footprint leaves the loaded world or covers a protected tile.";
            } else if (valid && target->collision.blocked(blocked)) {
                candidateStatus_ = "Overlaps existing collision.";
            }
        }, [](TilePosition, int, int) {});
        if (valid && location.footprintWidth * location.footprintLength > 1 &&
            (*std::ranges::max_element(location.groundHeights) - *std::ranges::min_element(location.groundHeights)) > 0.5f) {
            candidateStatus_ = "Steep site. Check that the models sit on the ground.";
        }
        if (!valid) {
            break;
        }
    }
    return valid;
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
        candidateTarget_.reset();
        overlayDirty_ = true;
        return;
    }
    const auto terrain = point ? worldScene_.pickPlacementTerrain(scene_, origin_, point->x, point->y) : std::nullopt;
    if (!terrain) {
        candidate_.reset();
        candidateTarget_.reset();
        candidateValid_ = false;
        candidateStatus_ = "Point at a visible terrain tile.";
        overlayDirty_ = true;
        return;
    }
    const LayerPosition target{terrain->tile.x + pending_->offsetX, terrain->tile.y + pending_->offsetY,
                               sourceLayer_ >= 0 ? sourceLayer_ : terrain->sourcePlane};
    if (candidateTarget_ == target) {
        return;
    }
    candidateTarget_ = target;
    overlayDirty_ = true;
    try {
        if (pending_->action == PendingPlacement::Action::Pivot) {
            const auto* group = selectedGroup();
            if (!group) {
                cancel();
                return;
            }
            auto next = *group;
            next.pivot = target;
            candidate_ = PlacementEdit{{}, {{*group, std::move(next)}}};
        } else if (pending_->asset) {
            auto placement = WorldSession::at(*pending_->asset, target);
            placement.spawn.rotation = static_cast<std::uint8_t>(pending_->turns);
            candidate_ = PlacementEdit{{{std::nullopt, placement}}, {}};
        } else {
            candidate_ = placements_.transform(selectedIds(), pending_->pivot, target, pending_->turns,
                pending_->action == PendingPlacement::Action::Duplicate);
        }
        candidateValid_ = validateCandidate(*candidate_);
    } catch (const std::exception& error) {
        candidate_.reset();
        candidateValid_ = false;
        candidateStatus_ = error.what();
    }
}

void SceneryEditor::acceptCandidate()
{
    if (pending_ && candidateValid_ && candidate_) {
        transact(*candidate_);
    }
}

Vec3 SceneryEditor::surfacePoint(int x, int y, int plane, float u, float v) const
{
    const auto* region = world_.regionAt({x, y, 0});
    const float height = region ? region->heightAt({x, y, plane}, {u, v}) : 0.0f;
    return {x - origin_.x + u, height + 0.025f, origin_.y - y - v};
}

void SceneryEditor::appendFootprint(const eld::world::Location& location, int sourcePlane, const Vec4& color)
{
    eld::render::RenderModel resource;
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
    overlays_.push_back({.model = eld::render::RenderModel::create(std::move(resource)), .transform = {}, .overlay = true});
}

void SceneryEditor::appendPivot(LayerPosition pivot)
{
    const auto* region = world_.regionAt({pivot.x, pivot.y, 0});
    if (!region || region->tile(pivot).scenePlane != worldScene_.plane()) {
        return;
    }
    eld::render::RenderModel resource;
    auto& mesh = resource.meshes.emplace_back();
    const auto center = surfacePoint(pivot.x, pivot.y, pivot.sourcePlane, 0.5f, 0.5f)
        + Vec3{0, 0.04f, 0};
    constexpr Vec4 blue{0.28f, 0.78f, 1, 1};
    for (const auto& size : {Vec3{0.45f, 0, 0.055f}, Vec3{0.055f, 0, 0.45f}}) {
        quad(mesh, {center + Vec3{-size.x, 0, -size.z}, center + Vec3{size.x, 0, -size.z},
                    center + Vec3{size.x, 0, size.z}, center + Vec3{-size.x, 0, size.z}}, blue);
    }
    resource.materials.push_back({.doubleSided = true, .unlit = true});
    mesh.sections.push_back({0, static_cast<std::uint32_t>(mesh.indices.size()), 0});
    overlays_.push_back({.model = eld::render::RenderModel::create(std::move(resource)), .transform = {}, .overlay = true});
}

void SceneryEditor::rebuildOverlays()
{
    overlays_.clear();
    if (!active_) {
        return;
    }
    if (terrainMode_) {
        appendTerrainPreview();
        return;
    }
    const bool ghost = candidate_ && !candidate_->placements.empty();
    const auto highlight = ghost
        ? (candidateValid_ ? Vec4{0.32f, 1, 0.68f, 0.72f} : Vec4{1, 0.25f, 0.2f, 0.72f})
        : Vec4{1, 0.84f, 0.38f, 1};
    const auto append = [&](const Placement& placement) {
        const auto* region = world_.region(placement.region);
        if (!region) {
            return;
        }
        const auto location = placements_.preview(placement, *region);
        if (location.tile.plane != worldScene_.plane()) {
            return;
        }
        auto objects = worldScene_.placementOverlay(location, origin_, highlight, ghost);
        if (ghost && objects.empty()) {
            candidateValid_ = false;
            candidateStatus_ = "A shape has no rendered model on its destination layer.";
        }
        appendFootprint(location, placement.spawn.level, {highlight.x, highlight.y, highlight.z, 0.42f});
        overlays_.insert(overlays_.end(), objects.begin(), objects.end());
    };
    if (ghost) {
        for (const auto& change : candidate_->placements) {
            append(*change.after);
        }
    } else {
        for (const auto id : selectedIds()) {
            append(*placements_.find(id));
        }
    }
    if (selectedIds().size() > 1) {
        if (const auto pivot = candidateTarget_ ? candidateTarget_ : selectionPivot()) {
            appendPivot(*pivot);
        }
    }
}

void SceneryEditor::update()
{
    if (pointerChanged_) {
        pointerChanged_ = false;
        if (terrainMode_) {
            moveTerrain(pointer_);
        } else {
            updateCandidate(pointer_);
        }
    }
    if (terrainPreviewDirty_) {
        previewTerrain();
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
        if (placements_.canEditTerrain()) {
            if (ImGui::RadioButton("Scenery", !terrainMode_)) {
                cancel();
                terrainMode_ = false;
                status_ = "Select scenery in the world view.";
            }
            ImGui::SameLine();
            if (ImGui::RadioButton("Terrain", terrainMode_)) {
                cancel();
                terrainMode_ = true;
                status_ = "Drag on terrain to make a stroke.";
            }
        }
        if (!terrainMode_) {
            if (!placements_.groups().empty()) {
                ImGui::SetNextItemWidth(-1);
                const auto* activeGroup = selectedGroup();
                if (ImGui::BeginCombo("##groups", activeGroup ? activeGroup->name.c_str() : "Saved groups")) {
                    for (const auto& [id, group] : placements_.groups()) {
                        ImGui::PushID(static_cast<int>(static_cast<std::uint64_t>(id)));
                        const auto label = group.name + " #" + std::to_string(static_cast<std::uint64_t>(id));
                        if (ImGui::Selectable(label.c_str(), activeGroup && activeGroup->id == id)) {
                            cancel();
                            selection_ = group.members;
                        }
                        ImGui::PopID();
                    }
                    ImGui::EndCombo();
                }
            }
            if (const auto placement = selected()) {
                const auto anchor = WorldSession::anchor(*placement);
                const auto definition = definitions_.find(placement->spawn.definitionId);
                if (const auto* group = selectedGroup()) {
                    ImGui::Text("%zu members", group->members.size());
                    ImGui::Text("Pivot %d, %d  L%d", group->pivot.x, group->pivot.y, group->pivot.sourcePlane);
                    if (ImGui::Button("Set pivot")) { choosePivot(); }
                    ImGui::SameLine();
                    if (ImGui::Button("Ungroup")) { ungroup(); }
                } else if (selectedIds().size() > 1) {
                    ImGui::Text("%zu placements", selectedIds().size());
                    if (ImGui::Button("Group selected")) { makeGroup(); }
                } else {
                    ImGui::TextWrapped("%s #%u", definition ? definition->name.c_str() : "Scenery", placement->spawn.definitionId);
                    ImGui::Text("Tile %d, %d   Layer %d", anchor.x, anchor.y, anchor.sourcePlane);
                    ImGui::Text("Shape %u   Turn %u", placement->spawn.shape, placement->spawn.rotation);
                }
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
            if (terrainMode_) {
                cancel();
            } else {
                candidateTarget_.reset();
                updateCandidate(pointer_);
            }
        }
        ImGui::Separator();
        if (terrainMode_) {
            drawTerrainControls();
        } else {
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
                            cancel();
                            pending_ = PendingPlacement{.action = PendingPlacement::Action::Asset,
                                .asset = placements_.create(entry.definition, entry.shape,
                                    {anchor.x, anchor.y, sourceLayer_ >= 0 ? sourceLayer_ : worldScene_.plane()})};
                            updateCandidate(pointer_);
                            status_ = "Click a terrain tile to place the asset.";
                        }
                    }
                }
            }
            ImGui::EndChild();
        }
    }
    ImGui::End();
    ImGui::Render();
    ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
}

} // namespace eld::client
