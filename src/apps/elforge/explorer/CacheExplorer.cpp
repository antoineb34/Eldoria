#include "explorer/CacheExplorer.h"
#include "studio/StudioToolbar.h"

#include "dump/AssetDumper.h"
#include "ui/ElForgeTheme.h"
#include "ui/IconButton.h"

#include <algorithm>
#include <cmath>
#include <exception>
#include <filesystem>
#include <string>

#include <imgui.h>

namespace eld::elforge {

CacheExplorer::CacheExplorer(const std::filesystem::path& cache, const std::filesystem::path& animationBindings,
                             std::filesystem::path output)
    : assets_(cache),
      animationPresentationCatalog_(animationBindings),
      animationLibrary_(assets_.sequences, assets_.frames),
      textureLibrary_(assets_.textures),
      modelLibrary_(assets_.models, textureLibrary_) {
  state_.outputDirectory = std::move(output);
}

void CacheExplorer::shutdown() {
  midiPlayer_.shutdown();
  viewportPanel_.shutdown();
}

bool CacheExplorer::initialize() {
  state_.viewportCameraPivot = {0.0f, 0.0f, 0.0f};

  state_.viewportCameraDistance = 650.0f;

  state_.camera.rotation = {0.42f, -0.55f, 0.0f};

  const float pitch = state_.camera.rotation.x;

  const float yaw = state_.camera.rotation.y;

  const eld::math::Vec3 forward{std::cos(pitch) * std::sin(yaw),
                                -std::sin(pitch),
                                std::cos(pitch) * std::cos(yaw)};

  state_.camera.position =
      state_.viewportCameraPivot - forward * state_.viewportCameraDistance;

  state_.camera.verticalFov = 1.04719755f;

  state_.camera.nearPlane = 1.0f;
  state_.camera.farPlane = 10000.0f;

  state_.camera.viewportWidth = 1;
  state_.camera.viewportHeight = 1;

  state_.rootNode = treeBuilder_.build(assets_);

  lastAnimationUpdateMs_ = SDL_GetTicks();

  if (!midiPlayer_.initialize()) {
    state_.midiView.playbackStatus = midiPlayer_.statusMessage();
  } else {
    state_.midiView.playbackStatus = "MIDI playback ready";
  }

  return true;
}

void CacheExplorer::handleEvent(const SDL_Event &event) {
  if (event.type == SDL_EVENT_KEY_DOWN && event.key.key == SDLK_F5 && !event.key.repeat) {
    cacheReloadRequested_ = true;
    return;
  }
  if (!placeActionTargetOnClick_ || !state_.activeNpc ||
      event.type != SDL_EVENT_MOUSE_BUTTON_DOWN ||
      event.button.button != SDL_BUTTON_LEFT) {
    return;
  }

  const float mouseX = event.button.x;
  const float mouseY = event.button.y;

  const float viewportLeft = static_cast<float>(state_.viewportX);

  const float viewportTop = static_cast<float>(state_.viewportY);

  const float viewportRight =
      viewportLeft + static_cast<float>(state_.viewportWidth);

  const float viewportBottom =
      viewportTop + static_cast<float>(state_.viewportHeight);

  if (mouseX < viewportLeft || mouseX >= viewportRight ||
      mouseY < viewportTop || mouseY >= viewportBottom) {
    return;
  }

  placeActionTargetFromViewport(mouseX, mouseY);
}

void CacheExplorer::reloadCacheViews() {
  assets_.refreshDefinitions();
  assets_.models.refresh();
  assets_.frames.refresh();
  assets_.regions.refresh();
  assets_.textures.refresh();
  assets_.sprites.refresh();
  assets_.titleSprites.refresh();
  assets_.title.refresh();
  assets_.fonts.refresh();
  assets_.widgets.refresh();
  assets_.midi.refresh();
  animationLibrary_.invalidate();
  modelLibrary_.invalidateMaterials();
  state_.rootNode = treeBuilder_.build(assets_);
  handleSelectionChanged();
}

void CacheExplorer::update() {
  if (std::exchange(cacheReloadRequested_, false)) {
    try {
      reloadCacheViews();
      cacheReloadStatus_ = "Cache views refreshed";
    } catch (const std::exception& error) {
      cacheReloadStatus_ = error.what();
    }
  }
  const std::uint64_t now = SDL_GetTicks();

  const std::uint64_t delta =
      lastAnimationUpdateMs_ == 0 ? 0 : now - lastAnimationUpdateMs_;

  lastAnimationUpdateMs_ = now;

  if (state_.selection.key != lastSelectedKey_) {
    lastSelectedKey_ = state_.selection.key;

    handleSelectionChanged();

    lastAnimationUpdateMs_ = now;

    return;
  }

  if (state_.animationExportAllRequested) {
    state_.animationExportAllRequested = false;

    try {
      const AnimationInspector relations(
          assets_.frames, assets_.sequences, animationLibrary_, assets_.npcs, assets_.locations,
          assets_.spotAnimations, assets_.items, assets_.widgets,
          animationPresentationCatalog_);

      const std::filesystem::path path = state_.exportPath(defaultAnimationRelationsExportPath());

      std::string error;

      if (exportAllAnimationInspections(relations, path, error)) {
        state_.animationExportStatus = "Exported: " + path.string();
      } else {
        state_.animationExportStatus = "Export failed: " + error;
      }
    } catch (const std::exception &exception) {
      state_.animationExportStatus =
          std::string("Export failed: ") + exception.what();
    }
  }

  if (state_.activeAnimation.has_value() &&
      !state_.animationView.previewUseIndices.empty() &&
      state_.animationView.selectedPreviewUseIndex !=
          state_.animationView.activePreviewUseIndex) {
    activateAnimationPreviewUse(state_.animationView.selectedPreviewUseIndex);
  }

  if (animationSource_.has_value() && animationPlayer_.update(delta)) {
    rebuildAnimationFrame();
  }
  if (modelAnimationPreview_ && modelAnimationPreview_->player.update(delta)) {
    try {
      state_.activePose = modelAnimationPreview_->object().pose;
    } catch (const std::exception& error) {
      modelAnimationPreview_->player.pause();
      modelForgeStatus_ = error.what();
    }
  }

  updateNpcActionEffects(delta);

  // An active semantic/composed action owns facing while this lock is on.
  // Moving the NPC or moving the target therefore recomputes yaw every
  // frame instead of taking a one-time snapshot at action start.
  if (lockNpcFacingToActionTarget_ && activeNpcAction_.has_value() &&
      state_.activeNpc) {
    faceNpcTowardActionTarget();
  }
}

void CacheExplorer::prepareViewport(SDL_Renderer *renderer) {
  viewportPanel_.prepareViewport(
      renderer,
      state_);
}

void CacheExplorer::renderViewport(SDL_Renderer *renderer) {
  viewportPanel_.renderViewport(
      renderer,
      state_,
      modelLibrary_,
      assets_.widgets,
      assets_.sprites);
}


void CacheExplorer::renderUi() {
  using eld::studio::Workspace;
  using eld::studio::Tool;

  auto* viewport = ImGui::GetMainViewport();

  ImGui::SetNextWindowPos(viewport->WorkPos);
  ImGui::SetNextWindowSize(viewport->WorkSize);

  constexpr auto flags =
      ImGuiWindowFlags_NoTitleBar |
      ImGuiWindowFlags_NoResize |
      ImGuiWindowFlags_NoMove |
      ImGuiWindowFlags_NoCollapse |
      ImGuiWindowFlags_NoBringToFrontOnFocus;


  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10, 10));
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(10, 6));
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(7, 7));
  ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 4.0f);
  ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 4.0f);

  ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(.08f,.09f,.11f,1));
  ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(.12f,.14f,.17f,1));
  ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(.18f,.21f,.25f,1));
  ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(.25f,.30f,.35f,1));
  ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(.27f,.42f,.34f,1));
  ImGui::PushStyleColor(ImGuiCol_HeaderActive, ImVec4(.27f,.42f,.34f,1));
  ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(.24f,.27f,.31f,1));

  ImGui::Begin("ElForge Studio", nullptr, flags);

  const auto actions =
      eld::studio::renderStudioToolbar(studio_);

  studioPlayRequested_ |= actions.play;

  if (actions.undo)
    state_.worldEditor.undoRequested = true;

  if (actions.redo)
    state_.worldEditor.redoRequested = true;

  ImGui::Separator();

  state_.studioWorldCanvas =
      studio_.workspace == Workspace::World;

  if (studio_.workspace == Workspace::World) {

    if (state_.activeMap) {
      studio_.activeRegion =
          state_.activeMap->indexEntry.regionId;

      ImGui::SetNextItemWidth(100.0f);

      int plane = static_cast<int>(state_.mapPlane);
      if (ImGui::SliderInt("Plane", &plane, 0, 3)) {
        state_.mapPlane = static_cast<std::size_t>(plane);
        state_.mapViewportDirty = true;
        state_.selectedMapLocationOrdinal.reset();
        state_.selectedMapTile.reset();
        studio_.selection.clear();
      }

      ImGui::SameLine();
      if (ImGui::Checkbox("Objects", &state_.mapShowLocs)) {
        state_.mapViewportDirty = true;
        state_.selectedMapLocationOrdinal.reset();
        studio_.selection.clear();
      }

      ImGui::SameLine();
      if (ImGui::Checkbox("Terrain", &state_.mapShowTerrain)) {
        state_.mapViewportDirty = true;
        state_.selectedMapTile.reset();
      }

      if (studio_.tool == Tool::Sculpt) {
        if (state_.worldEditor.tool ==
                WorldEditorTool::Select)
          state_.worldEditor.tool =
              WorldEditorTool::Raise;

        const char* brushes[] = {
            "Raise", "Lower", "Flatten", "Smooth"
        };

        int brush =
            static_cast<int>(state_.worldEditor.tool) - 1;

        if (ImGui::Combo("Brush", &brush, brushes, 4))
          state_.worldEditor.tool =
              static_cast<WorldEditorTool>(brush + 1);

        float radius =
            static_cast<float>(state_.worldEditor.brush.radius);
        float strength =
            static_cast<float>(state_.worldEditor.brush.strength);

        ImGui::SetNextItemWidth(160.0f);
        if (ImGui::SliderFloat("Radius", &radius, 1.0f, 12.0f))
          state_.worldEditor.brush.radius = radius;

        ImGui::SameLine();
        ImGui::SetNextItemWidth(160.0f);
        if (ImGui::SliderFloat("Strength", &strength, 0.0625f, 1.0f))
          state_.worldEditor.brush.strength = strength;

      } else {
        state_.worldEditor.tool =
            WorldEditorTool::Select;
      }

      if (!hasWorldDraft()) {
        if (ImGui::Button("Edit this region"))
          openSelectedWorldDraft();

        ImGui::SameLine();
        ImGui::TextDisabled("Read-only preview");
      } else {
        ImGui::TextDisabled("Shared world draft");
      }
    } else {
      ImGui::TextUnformatted(
          "Choose a map region to start building.");
    }

    state_.worldEditor.enabled = true;
    state_.worldEditor.brush.constrainHeight = true;
    state_.studioTool = studio_.tool;

    updateWorldEditor();

  } else if (studio_.workspace == Workspace::Assets) {

    if (ImGui::Button("Models"))
      modelForgeOpen_ = true;

    ImGui::SameLine();
    if (ImGui::Button("Images and textures"))
      imageForgeOpen_ = true;

    ImGui::SameLine();
    if (ImGui::Button("Definitions"))
      definitionForgeOpen_ = true;

    ImGui::SameLine();
    if (ImGui::Button("Animations"))
      animationForgeOpen_ = true;

  } else if (studio_.workspace == Workspace::Gameplay) {

    ImGui::TextDisabled(
        "Gameplay assets and definitions");

    if (ImGui::Button("Edit definitions"))
      definitionForgeOpen_ = true;

  } else {
    ImGui::TextUnformatted("Agent collaboration");
    ImGui::TextDisabled(
        "F8 opens the live observation workspace.");
  }



  if (!worldForgeStatus_.empty() &&
      studio_.workspace == Workspace::World)
    ImGui::TextWrapped("%s", worldForgeStatus_.c_str());

  ImGui::Separator();

  const auto available = ImGui::GetContentRegionAvail();
  const float spacing = ImGui::GetStyle().ItemSpacing.x;


  const bool world =
      studio_.workspace == Workspace::World;

  const float navigationWidth =
      std::clamp(available.x * 0.17f, 160.0f, 240.0f);

  const bool showInspector =
      world && studio_.inspector && available.x > 800.0f;

  const float inspectorWidth = showInspector
      ? std::clamp(available.x * 0.21f, 220.0f, 300.0f)
      : 0.0f;

  const float canvasWidth = std::max(
      120.0f,
      available.x - navigationWidth - spacing
      - (showInspector ? inspectorWidth + spacing : 0.0f));

  const bool showLibrary =
      world && studio_.assetLibrary && available.y > 350.0f;

  const float libraryHeight = showLibrary
      ? std::clamp(available.y * 0.25f, 140.0f, 240.0f)
      : 0.0f;

  const float height = std::max(
      100.0f,
      available.y -
      (showLibrary ? libraryHeight + spacing : 0.0f));

  treePanel_.render(state_, navigationWidth, height);

  ImGui::SameLine();

  viewportPanel_.render(
      state_, canvasWidth, height, midiPlayer_,
      [this]() { renderAnimationControls(); });

  if (showInspector) {
    ImGui::SameLine();

    ImGui::BeginChild(
        "StudioInspector",
        ImVec2(inspectorWidth, height),
        true);

    ImGui::TextUnformatted("Inspector");
    ImGui::Separator();

    if (!state_.activeMap) {
      ImGui::TextDisabled("No world region selected.");
    } else {
      ImGui::Text("Region %u",
          unsigned(state_.activeMap->indexEntry.regionId));

      ImGui::Text("Plane %zu", state_.mapPlane);

      ImGui::Spacing();
      ImGui::TextUnformatted("Selection");
      ImGui::Separator();

      if (state_.selectedMapLocationOrdinal) {
        const auto ordinal =
            *state_.selectedMapLocationOrdinal;

        for (const auto location :
             state_.activeMap->region.locations()) {
          if (location.ordinal != ordinal)
            continue;

          ImGui::TextUnformatted("World object");
          ImGui::Text("X: %d", int(location.tile.x));
          ImGui::Text("Y: %d", int(location.tile.y));
          ImGui::Text("Plane: %d", int(location.tile.plane));

          if (!studio_.selection.empty()) {
            ImGui::Text("Placement: %llu",
                static_cast<unsigned long long>(
                    studio_.selection.front().placement));
          }

          break;
        }
      } else if (state_.selectedMapTile) {
        const auto tile = selectedWorldTile();

        if (tile) {
          ImGui::TextUnformatted("Terrain tile");
          ImGui::Text("X: %d", int(tile->x));
          ImGui::Text("Y: %d", int(tile->y));
          ImGui::Text("Plane: %d", int(tile->plane));
        }
      } else {
        ImGui::TextDisabled("Click an object or terrain.");
      }

      ImGui::Spacing();
      ImGui::TextUnformatted("Active tool");
      ImGui::Separator();

      switch (studio_.tool) {
        case Tool::Select:
          ImGui::TextWrapped("Click to select.");
          break;
        case Tool::Move:
          ImGui::TextWrapped("Drag an object to its new position.");
          break;
        case Tool::Rotate:
          ImGui::TextWrapped("Click an object to rotate it.");
          break;
        case Tool::Place:
          if (studio_.placementAsset) {
            const auto asset =
                assets_.locations.find(*studio_.placementAsset);

            if (asset)
              ImGui::TextWrapped("%s", asset->name.c_str());

            ImGui::Text("Asset #%u",
                unsigned(*studio_.placementAsset));
          } else {
            ImGui::TextDisabled("Choose an asset below.");
          }

          ImGui::SetNextItemWidth(-1);
          ImGui::SliderInt("Rotation", &studio_.rotation, 0, 3);
          ImGui::TextWrapped("Click terrain to place the object.");
          break;
        case Tool::Sculpt:
          ImGui::TextWrapped("Click and drag to sculpt terrain.");
          break;
        case Tool::Paint:
          ImGui::SetNextItemWidth(-1);
          ImGui::InputInt("Material", &worldEditValue_);
          worldEditValue_ = std::clamp(worldEditValue_, 0, 255);
          ImGui::TextWrapped("Click terrain to apply material.");
          break;
        case Tool::Erase:
          ImGui::TextWrapped("Click an object to remove it.");
          break;
      }

      ImGui::Spacing();
      ImGui::TextUnformatted("World status");
      ImGui::Separator();

      ImGui::TextUnformatted(
          state_.worldEditor.draftOpen
              ? "Editable draft"
              : "Read-only");

      ImGui::TextWrapped("%s",
          state_.worldEditor.status.c_str());
    }

    ImGui::EndChild();
  }


  if (showLibrary) {
    ImGui::BeginChild(
        "StudioAssetLibrary",
        ImVec2(0, libraryHeight),
        true);

    ImGui::TextUnformatted("Asset library");
    ImGui::SameLine();

    static ImGuiTextFilter filter;

    filter.Draw("##AssetSearch", 240.0f);

    ImGui::SameLine();

    if (ImGui::Button("Trees"))
      filter = ImGuiTextFilter("tree");

    ImGui::SameLine();

    if (ImGui::Button("Rocks"))
      filter = ImGuiTextFilter("rock");

    ImGui::SameLine();

    if (ImGui::Button("Furniture"))
      filter = ImGuiTextFilter("chair,table,bench");

    ImGui::SameLine();

    if (ImGui::Button("All"))
      filter.Clear();

    ImGui::Separator();

    struct AssetEntry {
      std::uint16_t id;
      std::string name;
      int width;
      int length;
    };

    static std::vector<AssetEntry> catalog;
    static std::vector<std::size_t> matches;
    static std::string previousFilter = "\x01";
    static bool initialized = false;

    const bool refresh =
        ImGui::Button("Refresh catalog");

    if (!initialized || refresh) {
      catalog.clear();

      for (const auto id : assets_.locations.listIds()) {
        try {
          const auto definition = assets_.locations.find(id);

          if (!definition ||
              definition->models.empty() ||
              definition->name.empty() ||
              definition->name == "null")
            continue;

          const bool placeable = std::any_of(
              definition->models.begin(),
              definition->models.end(),
              [](const auto& model) {
                return !model.type || *model.type == 10;
              });

          if (!placeable)
            continue;

          catalog.push_back({
              id,
              definition->name,
              int(definition->width),
              int(definition->length)
          });
        } catch (const std::exception&) {
          // Invalid definitions cannot be placed.
        }
      }

      initialized = true;
    }

    if (refresh || previousFilter != filter.InputBuf) {

      previousFilter = filter.InputBuf;
      matches.clear();

      for (std::size_t i = 0; i < catalog.size(); ++i) {
        const auto& asset = catalog[i];

        const auto searchable =
            asset.name + " #" + std::to_string(asset.id);

        if (filter.PassFilter(searchable.c_str()))
          matches.push_back(i);
      }
    }

    ImGui::SameLine();
    ImGui::TextDisabled("%zu objects", matches.size());

    ImGui::BeginChild("AssetResults", ImVec2(0, 0));

    const float cardWidth = 150.0f;
    const int columns = std::max(
        1, int(ImGui::GetContentRegionAvail().x /
               (cardWidth + spacing)));

    ImGuiListClipper clipper;
    clipper.Begin(
        int((matches.size() + columns - 1) / columns),
        64.0f + ImGui::GetStyle().ItemSpacing.y);

    while (clipper.Step()) {
      for (int row = clipper.DisplayStart;
           row < clipper.DisplayEnd; ++row) {

        for (int col = 0; col < columns; ++col) {
          const auto index =
              std::size_t(row * columns + col);

          if (index >= matches.size())
            break;

          const auto& asset = catalog[matches[index]];

          if (col != 0)
            ImGui::SameLine();

          ImGui::PushID(int(asset.id));

          const bool selected =
              studio_.placementAsset == asset.id;

          if (selected)
            ImGui::PushStyleColor(
                ImGuiCol_Button,
                ImGui::GetStyleColorVec4(ImGuiCol_HeaderActive));

          const auto label =
              asset.name + "\n#" +
              std::to_string(asset.id) + " | " +
              std::to_string(asset.width) + "x" +
              std::to_string(asset.length);

          if (ImGui::Button(
                  label.c_str(), ImVec2(cardWidth, 64.0f))) {
            studio_.placementAsset = asset.id;
            studio_.activate(Tool::Place);
            state_.worldClick.reset();
            state_.worldEditor.gesture.cancel();
          }

          if (selected)
            ImGui::PopStyleColor();

          if (ImGui::IsItemHovered())
            ImGui::SetTooltip(
                "%s\nClick to equip placement tool",
                asset.name.c_str());

          ImGui::PopID();
        }
      }
    }

    ImGui::EndChild();
    ImGui::EndChild();
  }

  ImGui::End();
  ImGui::PopStyleColor(7);
  ImGui::PopStyleVar(5);

  if (studio_.workspace == Workspace::Assets ||
      studio_.diagnostics) {
    renderImageForge();
    renderDefinitionForge();
    renderAnimationForge();
    renderModelForge();
  }

  if (studio_.workspace == Workspace::Gameplay)
    renderDefinitionForge();

  if (studio_.diagnostics) {
    worldForgeOpen_ = true;
    renderWorldForge();
  }
}

} // namespace eld::elforge
