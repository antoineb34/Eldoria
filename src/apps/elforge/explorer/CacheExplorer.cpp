#include "views/spot_animation/SpotAnimationView.h"
#include "explorer/CacheExplorer.h"
#include "studio/StudioToolbar.h"
#include "graphics/appearance/LocationAppearanceBuilder.h"
#include "graphics/appearance/NpcAppearanceBuilder.h"
#include "graphics/appearance/ItemAppearanceBuilder.h"
#include "graphics/appearance/PlayerAppearanceBuilder.h"
#include "sprite/SpriteBuilder.h"
#include "render/backend/software/SoftwareRenderer.h"

#include "dump/AssetDumper.h"
#include "ui/ElForgeTheme.h"
#include "ui/IconButton.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <cstdlib>
#include <string>

#include <imgui.h>

namespace eld::elforge {

CacheExplorer::CacheExplorer(const std::filesystem::path& cache, const std::filesystem::path& animationBindings,
                             std::filesystem::path output)
    : sourceCachePath_(std::filesystem::absolute(cache)),
      assets_(cache),
      animationPresentationCatalog_(animationBindings),
      animationLibrary_(assets_.sequences, assets_.frames),
      textureLibrary_(assets_.textures),
      modelLibrary_(assets_.models, textureLibrary_) {
  state_.outputDirectory = std::move(output);
}

void CacheExplorer::shutdown() {
  saveStudioSettings();
  clearAssetThumbnails();
  thumbnailRenderer_ = nullptr;
  midiPlayer_.shutdown();
  viewportPanel_.shutdown();
}

bool CacheExplorer::initialize() {
  loadStudioSettings();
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
  clearAssetThumbnails();
  relationshipsPanel_.invalidate();
  hexInspector_.invalidate();
  state_.previewAsset.reset();
  state_.placementPreview.reset();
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
  if (thumbnailRenderer_ != renderer) {
    clearAssetThumbnails();
    thumbnailRenderer_ = renderer;
  }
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



void CacheExplorer::clearAssetThumbnails() {
  clearAnimationThumbnails();
  for (const auto& [id, texture] : thumbnails_) {
    if (texture)
      SDL_DestroyTexture(texture);
  }
  thumbnails_.clear();
}


void CacheExplorer::clearAnimationThumbnails() {
  for (auto& [id,preview] : animationThumbnails_) {
    if (preview.texture)
      SDL_DestroyTexture(preview.texture);
  }

  animationThumbnails_.clear();
  animationThumbnailSource_.clear();
}

SDL_Texture* CacheExplorer::animationThumbnail(
    std::uint16_t sequenceId,bool hovered) {

  if (!thumbnailRenderer_ || !animationSource_)
    return nullptr;

  if (animationThumbnailSource_ != state_.selection.key) {
    clearAnimationThumbnails();
    animationThumbnailSource_ = state_.selection.key;
  }

  try {
    const auto sequence = animationLibrary_.find(sequenceId);

    if (!sequence || sequence->frames.empty())
      return nullptr;

    const auto sample =
        eld::graphics::AnimationPlayer::sample(
            *sequence,
            hovered ? ImGui::GetTime()*1000.0 : 0.0,
            true);

    const auto index = sample.index;

    if (index >= sequence->frames.size())
      return nullptr;

    auto& preview = animationThumbnails_[sequenceId];

    if (preview.texture && preview.frame == index)
      return preview.texture;

    if (thumbnailBudget_ <= 0)
      return preview.texture;

    --thumbnailBudget_;

    const auto& resolved = sequence->frames[index].primary;

    auto animated = modelAnimator_.apply(
        *animationSource_,
        resolved.frame(),
        resolved.skeleton().slots);

    auto displayMesh = std::move(animated.mesh);

    if (animationTargetKind_ == AnimationTargetKind::Location &&
        state_.activeLocation) {

      eld::graphics::LocationAppearanceBuilder::
          prepareAnimatedMesh(
              *state_.activeLocation,displayMesh);

    } else if (
        animationTargetKind_ == AnimationTargetKind::SpotAnimation &&
        state_.activeSpotAnimation) {

      const SpotAnimationView view;

      view.prepareAnimatedMesh(
          state_.activeSpotAnimation->definition,
          displayMesh);
    }

    const auto model = modelLibrary_.create(displayMesh);

    if (!model || !model->bounds)
      return preview.texture;

    auto*& texture = preview.texture;

    const auto& bounds = *model->bounds;
    const auto center =
        (bounds.minimum + bounds.maximum) * 0.5f;

    const auto extent =
        bounds.maximum - bounds.minimum;

    const float radius = std::max(
        0.01f,
        std::sqrt(
            extent.x * extent.x +
            extent.y * extent.y +
            extent.z * extent.z) * 0.5f);

    eld::render::RenderScene scene;

    constexpr int size = 128;

    scene.camera.viewportWidth = size;
    scene.camera.viewportHeight = size;
    scene.camera.verticalFov = 0.78f;
    scene.camera.rotation = {0.40f, -0.65f, 0.0f};

    const float pitch = scene.camera.rotation.x;
    const float yaw = scene.camera.rotation.y;

    const eld::math::Vec3 forward{
        std::cos(pitch) * std::sin(yaw),
        -std::sin(pitch),
        std::cos(pitch) * std::cos(yaw)
    };

    const float distance = radius * 3.2f;

    scene.camera.position = center - forward * distance;
    scene.camera.nearPlane = radius * 0.01f;
    scene.camera.farPlane = radius * 12.0f;

    eld::render::RenderObject object;
    object.model = model;
    scene.objects.push_back(std::move(object));

    const eld::render::SoftwareRenderer renderer;

    const auto frame = renderer.render(
        scene, {30, 35, 42, 255});

    static_assert(
        sizeof(eld::render::ColorPixel) == 4);

    if (!texture)
      texture = SDL_CreateTexture(
        thumbnailRenderer_,
        SDL_PIXELFORMAT_RGBA32,
        SDL_TEXTUREACCESS_STATIC,
        size, size);

    if (texture &&
        !SDL_UpdateTexture(
            texture, nullptr,
            frame.color().data(), size * 4)) {
      SDL_DestroyTexture(texture);
      texture = nullptr;
    }


    preview.frame = index;
    return preview.texture;

  } catch (const std::exception&) {
    return nullptr;
  }
}

SDL_Texture* CacheExplorer::assetThumbnail(eld::asset::AssetIdentity identity) {
  if (const auto found = thumbnails_.find(identity);
      found != thumbnails_.end())
    return found->second;

  if (!thumbnailRenderer_ || thumbnailBudget_ <= 0)
    return nullptr;

  --thumbnailBudget_;

  SDL_Texture* texture = nullptr;

  try {
    using K = eld::asset::AssetKind;
    const auto id = identity.id;

    const auto upload = [&](int width, int height,
                            const void* pixels) -> SDL_Texture* {
      if (width <= 0 || height <= 0 || !pixels)
        return nullptr;

      auto* result = SDL_CreateTexture(
          thumbnailRenderer_, SDL_PIXELFORMAT_RGBA32,
          SDL_TEXTUREACCESS_STATIC, width, height);

      if (!result)
        return nullptr;

      if (!SDL_UpdateTexture(
              result, nullptr, pixels, width * 4)) {
        SDL_DestroyTexture(result);
        return nullptr;
      }

      SDL_SetTextureBlendMode(result, SDL_BLENDMODE_BLEND);
      SDL_SetTextureScaleMode(result, SDL_SCALEMODE_NEAREST);

      return result;
    };

    if (identity.kind == K::Texture) {
      if (const auto image = textureLibrary_.find(id)) {
        texture = upload(
            image->width, image->height, image->rgba.data());
      }

      thumbnails_[identity] = texture;
      return texture;
    }

    if (identity.kind == K::Sprite ||
        identity.kind == K::TitleSprite) {
      auto& store = identity.kind == K::TitleSprite
          ? assets_.titleSprites : assets_.sprites;

      if (const auto group = store.find(id, 0)) {
        const auto image =
            eld::graphics::SpriteBuilder{}.build(*group, 0);

        texture = upload(
            image.width, image.height, image.bytes().data());
      }

      thumbnails_[identity] = texture;
      return texture;
    }

    std::shared_ptr<const eld::render::RenderModel> model;

    switch (identity.kind) {
      case K::Model:
        model = modelLibrary_.get(id);
        break;

      case K::Location:
        if (const auto definition = assets_.locations.find(id)) {
          eld::graphics::LocationAppearanceBuilder builder(
              assets_.models, modelLibrary_);

          model = builder.build(id, *definition, 10, 0);

          if (!model) {
            if (const auto mesh = builder.buildPreview(
                    *definition, assets_.models))
              model = modelLibrary_.create(*mesh);
          }
        }
        break;

      case K::Npc:
        if (const auto definition = assets_.npcs.find(id)) {
          if (const auto mesh =
                  eld::graphics::NpcAppearanceBuilder{}.build(
                      *definition, assets_.models))
            model = modelLibrary_.create(*mesh);
        }
        break;

      case K::Item:
        if (const auto definition = assets_.items.find(id)) {
          if (const auto mesh =
                  eld::graphics::ItemAppearanceBuilder{}.buildInventory(
                      *definition, assets_.models))
            model = modelLibrary_.create(*mesh);
        }
        break;

      case K::IdentityKit:
        if (const auto definition = assets_.identityKits.find(id)) {
          if (const auto mesh =
                  eld::graphics::PlayerAppearanceBuilder{}.buildKit(
                      *definition, assets_.models))
            model = modelLibrary_.create(*mesh);
        }
        break;

      default:
        break;
    }

    if (!model || !model->bounds) {
      thumbnails_[identity] = nullptr;
      return nullptr;
    }

    const auto& bounds = *model->bounds;
    const auto center =
        (bounds.minimum + bounds.maximum) * 0.5f;

    const auto extent =
        bounds.maximum - bounds.minimum;

    const float radius = std::max(
        0.01f,
        std::sqrt(
            extent.x * extent.x +
            extent.y * extent.y +
            extent.z * extent.z) * 0.5f);

    eld::render::RenderScene scene;

    constexpr int size = 128;

    scene.camera.viewportWidth = size;
    scene.camera.viewportHeight = size;
    scene.camera.verticalFov = 0.78f;
    scene.camera.rotation = {0.40f, -0.65f, 0.0f};

    const float pitch = scene.camera.rotation.x;
    const float yaw = scene.camera.rotation.y;

    const eld::math::Vec3 forward{
        std::cos(pitch) * std::sin(yaw),
        -std::sin(pitch),
        std::cos(pitch) * std::cos(yaw)
    };

    const float distance = radius * 3.2f;

    scene.camera.position = center - forward * distance;
    scene.camera.nearPlane = radius * 0.01f;
    scene.camera.farPlane = radius * 12.0f;

    eld::render::RenderObject object;
    object.model = model;
    scene.objects.push_back(std::move(object));

    const eld::render::SoftwareRenderer renderer;

    const auto frame = renderer.render(
        scene, {30, 35, 42, 255});

    static_assert(
        sizeof(eld::render::ColorPixel) == 4);

    texture = SDL_CreateTexture(
        thumbnailRenderer_,
        SDL_PIXELFORMAT_RGBA32,
        SDL_TEXTUREACCESS_STATIC,
        size, size);

    if (texture &&
        !SDL_UpdateTexture(
            texture, nullptr,
            frame.color().data(), size * 4)) {
      SDL_DestroyTexture(texture);
      texture = nullptr;
    }

  } catch (const std::exception&) {
    if (texture)
      SDL_DestroyTexture(texture);
    texture = nullptr;
  }

  thumbnails_[identity] = texture;
  return texture;
}


std::filesystem::path CacheExplorer::studioSettingsPath() const {
  if (const auto* config = std::getenv("XDG_CONFIG_HOME");
      config && *config)
    return std::filesystem::path(config) /
        "elforge/studio-layout.conf";

  if (const auto* home = std::getenv("HOME");
      home && *home)
    return std::filesystem::path(home) /
        ".config/elforge/studio-layout.conf";

  return {};
}

void CacheExplorer::loadStudioSettings() {
  const auto path = studioSettingsPath();

  if (path.empty())
    return;

  std::ifstream input(path);

  float navigation, inspector, library;
  bool showInspector, showLibrary;

  if (input >> navigation >> inspector >> library
            >> showInspector >> showLibrary) {

    if (!std::isfinite(navigation) ||
        !std::isfinite(inspector) ||
        !std::isfinite(library))
      return;

    navigationRatio_ =
        std::clamp(navigation, 0.12f, 0.28f);
    inspectorRatio_ =
        std::clamp(inspector, 0.15f, 0.30f);
    libraryRatio_ =
        std::clamp(library, 0.20f, 0.45f);

    studio_.inspector = showInspector;
    studio_.assetLibrary = showLibrary;


  }
}

void CacheExplorer::saveStudioSettings() const {
  try {
    const auto path = studioSettingsPath();

    if (path.empty())
      return;

    std::filesystem::create_directories(
        path.parent_path());

    auto temporary = path;
    temporary += ".tmp";

    std::ofstream output(temporary);

    output << navigationRatio_ << ' '
           << inspectorRatio_ << ' '
           << libraryRatio_ << '\n'
           << studio_.inspector << ' '
           << studio_.assetLibrary << '\n'
           << compactLayout_ << '\n';

    output.close();

    if (output)
      std::filesystem::rename(temporary, path);

  } catch (const std::exception& error) {
    SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION,
        "Studio settings: %s", error.what());
  }
}

void CacheExplorer::renderStudioDocuments() {
  using eld::studio::Workspace;
  const auto isModel = [](const CacheSelection& s) {
    return s.key.starts_with("forge/shared-model/");
  };
  auto current = state_.selection;
  const bool modelEditor = studio_.workspace == Workspace::Modeling ||
      studio_.workspace == Workspace::Materials || studio_.workspace == Workspace::Animation;
  if (modelEditor && !sharedModelName_.empty()) {
    current = {.type=CacheTreeNodeType::Model,.label=sharedModelName_,.key="forge/shared-model/"+sharedModelName_};
  }
  if (studio_.workspace == Workspace::World && current.type == CacheTreeNodeType::MapRegion && current.regionId >= 0 && current.key.empty())
    current.key = "studio/region/" + std::to_string(current.regionId);
  const bool valid = (modelEditor && isModel(current)) ||
      (studio_.workspace == Workspace::Assets && (current.type == CacheTreeNodeType::Npc || current.type == CacheTreeNodeType::Location)) ||
      (studio_.workspace == Workspace::World && current.type == CacheTreeNodeType::MapRegion);
  if (valid && !current.key.empty() && std::none_of(studioDocuments_.begin(),studioDocuments_.end(),[&](const auto& d){return d.key==current.key;}))
    studioDocuments_.push_back(current);
  if (ui::iconButton("StudioCreateGlobal",ui::Icon::Plus,"Create new document",ImVec2(28,24))) ImGui::OpenPopup("StudioCreateGlobalMenu");
  if (ImGui::BeginPopup("StudioCreateGlobalMenu")) {
    if (ImGui::MenuItem("3D model")) { studio_.activate(Workspace::Modeling); studioNewModelRequested_=true; }
    try {
      if (ImGui::MenuItem("NPC")) { studio_.activate(Workspace::Assets); createStudioAsset(eld::forge::DefinitionFamily::Npc); }
      if (ImGui::MenuItem("Location / scenery")) { studio_.activate(Workspace::Assets); createStudioAsset(eld::forge::DefinitionFamily::Location); }
    } catch (const std::exception& e) { studioDefinitionStatus_=e.what(); }
    if (ImGui::MenuItem("World region tools")) studio_.activate(Workspace::World);
    ImGui::EndPopup();
  }
  ImGui::SameLine();
  // Explorer is available from the application navigation bar.
  if (ImGui::BeginTabBar("##GlobalStudioDocuments",ImGuiTabBarFlags_FittingPolicyScroll)) {
    std::optional<CacheSelection> chosen;
    for (const auto& d:studioDocuments_) {
      const auto label=(d.label.empty()?d.key:d.label)+"###global-"+d.key;
      if (ImGui::BeginTabItem(label.c_str(),nullptr,ImGuiTabItemFlags_None)) {
        if (ImGui::IsItemClicked() && (!valid || d.key!=current.key)) chosen=d;
        ImGui::EndTabItem();
      } else if (ImGui::IsItemClicked()) chosen=d;
    }
    ImGui::EndTabBar();
    if (chosen) {
      if (isModel(*chosen)) {
        studio_.activate(Workspace::Modeling);
        studioRequestedModelDraft_=chosen->key.substr(std::string("forge/shared-model/").size());
      } else {
        studio_.activate(chosen->type==CacheTreeNodeType::MapRegion?Workspace::World:Workspace::Assets);
        state_.selection=*chosen;
        lastSelectedKey_=state_.selection.key;
        try { handleSelectionChanged(); } catch (const std::exception& e) { studioDefinitionStatus_=e.what(); }
      }
    }
  }
}

void CacheExplorer::renderUi() {
  thumbnailBudget_ = 2;

  if (explorerMode_) {
    renderCacheExplorerUi();
    return;
  }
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


  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, compactLayout_ ? ImVec2(4, 4) : ImVec2(10, 10));
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, compactLayout_ ? ImVec2(7, 4) : ImVec2(10, 6));
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, compactLayout_ ? ImVec2(4, 4) : ImVec2(7, 7));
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

  const auto previousWorkspace = studio_.workspace;

  // Keep the full toolset available without occupying the resting canvas.
  static bool advancedStudioControls = false;
  if (ui::iconButton("StudioAdvanced", ui::Icon::Info,
                     "Show or hide advanced Studio controls", ImVec2(28,24), advancedStudioControls))
    advancedStudioControls = !advancedStudioControls;
  ImGui::SameLine();
  if (ImGui::Button("Workspace")) ImGui::OpenPopup("StudioWorkspaceMenu");
  if (ImGui::BeginPopup("StudioWorkspaceMenu")) {
    if (ImGui::MenuItem("Assets")) studio_.activate(Workspace::Assets);
    if (ImGui::MenuItem("Modeling")) studio_.activate(Workspace::Modeling);
    if (ImGui::MenuItem("Materials")) studio_.activate(Workspace::Materials);
    if (ImGui::MenuItem("Animation")) studio_.activate(Workspace::Animation);
    if (ImGui::MenuItem("World")) studio_.activate(Workspace::World);
    if (ImGui::MenuItem("Gameplay")) studio_.activate(Workspace::Gameplay);
    if (ImGui::MenuItem("Agents")) studio_.activate(Workspace::Agents);
    ImGui::EndPopup();
  }
  eld::studio::ToolbarActions actions;
  if (advancedStudioControls || studio_.workspace == Workspace::World)
    actions = eld::studio::renderStudioToolbar(studio_, compactLayout_);

  if (previousWorkspace != studio_.workspace &&
      studio_.workspace == Workspace::Assets) {

    const auto found =
        studioDefinitionDrafts_.find(state_.selection.key);

    if (found != studioDefinitionDrafts_.end() &&
        found->second) {
      try {
        previewStudioDefinition();
      } catch (const std::exception& error) {
        studioDefinitionStatus_ = error.what();
      }
    }
  }

  studioPlayRequested_ |= actions.play;

  static std::optional<CacheSelection> lastWorldSelection;
  if (previousWorkspace != studio_.workspace) {
    if (previousWorkspace == Workspace::World && state_.activeMap)
      lastWorldSelection = state_.selection;
    if (studio_.workspace == Workspace::World) {
      state_.selection = lastWorldSelection.value_or(CacheSelection{});
      lastSelectedKey_ = state_.selection.key;
      handleSelectionChanged();
      state_.studioSelectedMesh.reset();
      state_.studioElements.clear();
      state_.studioPendingMove.reset();
      state_.studioDragPreview.reset();
    }
  }

  renderStudioDocuments();
  if (explorerMode_) { ImGui::End(); ImGui::PopStyleColor(7); ImGui::PopStyleVar(5); return; }

  if (studio_.workspace == Workspace::Modeling ||
      studio_.workspace == Workspace::Materials ||
      studio_.workspace == Workspace::Animation) {
    ImGui::Separator();

    state_.studioWorldCanvas = false;
    state_.compactWorldCanvas = false;
    state_.worldEditor.enabled = false;
    if (authoringHost_) {
      renderSharedModelForge(true);
    } else {
      ImGui::TextWrapped("Start Studio with --host-authoring to enable shared model documents.");
    }

    ImGui::End();
    ImGui::PopStyleColor(7);
    ImGui::PopStyleVar(5);
    return;
  }

  renderStudioProjectMenu();

  if (ImGui::GetIO().KeyCtrl &&
      ImGui::IsKeyPressed(ImGuiKey_S, false)) {
    try {
      saveStudioAssetDrafts();
      worldForgeStatus_ = studioDefinitionStatus_;
    } catch (const std::exception& error) {
      studioDefinitionStatus_ = error.what();
      worldForgeStatus_ = error.what();
    }
  }

  if (studio_.workspace == Workspace::World) {

    const auto& io = ImGui::GetIO();

    if (!io.WantTextInput &&
        !ImGui::IsAnyItemActive()) {

      if (ImGui::IsKeyPressed(ImGuiKey_Tab, false))
        immersiveLayout_ = !immersiveLayout_;

      if (io.KeyCtrl) {
        if (ImGui::IsKeyPressed(ImGuiKey_1, false))
          compactHierarchy_ = !compactHierarchy_;

        if (ImGui::IsKeyPressed(ImGuiKey_2, false))
          compactInspector_ = !compactInspector_;

        if (ImGui::IsKeyPressed(ImGuiKey_3, false))
          compactLibrary_ = !compactLibrary_;
      }
    }

    ImGui::SameLine();

    if (ImGui::SmallButton(
            immersiveLayout_ ? "Restore" : "Maximize"))
      immersiveLayout_ = !immersiveLayout_;

    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Tab - maximize world viewport");

    if (compactLayout_ && !immersiveLayout_) {
      ImGui::SameLine();

      if (ImGui::SmallButton("Hierarchy"))
        compactHierarchy_ = !compactHierarchy_;

      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Ctrl+1 - scene hierarchy");

      ImGui::SameLine();

      if (ImGui::SmallButton("Inspector"))
        compactInspector_ = !compactInspector_;

      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Ctrl+2 - inspector");

      ImGui::SameLine();

      if (ImGui::SmallButton("Library"))
        compactLibrary_ = !compactLibrary_;

      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Ctrl+3 - asset library");
    }
  }

  if (actions.undo)
    state_.worldEditor.undoRequested = true;

  if (actions.redo)
    state_.worldEditor.redoRequested = true;

  ImGui::Separator();

  state_.studioWorldCanvas =
      studio_.workspace == Workspace::World;

  if (!state_.studioWorldCanvas) {
    state_.paintStroke.reset();
    state_.objectDrag.reset();
    state_.worldClick.reset();
    state_.worldEditor.gesture.cancel();
    state_.worldEditor.pendingStroke.reset();
  }

  if (studio_.workspace == Workspace::World) {

    if (ImGui::SmallButton("Open region")) {
      studioRegionBrowser_ = true;
      compactHierarchy_ = true;
      immersiveLayout_ = false;
    }

    ImGui::SameLine();

    if (state_.activeMap) {
      studio_.activeRegion =
          state_.activeMap->indexEntry.regionId;

      if (ImGui::Button("Perspective")) {
        state_.mapYaw = 0.75f;
        state_.mapPitch = 0.62f;
        state_.mapViewportDirty = true;
      }

      ImGui::SameLine();

      if (ImGui::Button("Top")) {
        state_.mapYaw = 0.0f;
        state_.mapPitch = 1.56f;
        state_.mapViewportDirty = true;
      }

      ImGui::SameLine();

      if (ImGui::Button("Frame region")) {
        state_.activeMap->cameraOffset = {};
        state_.mapDistance = 82.0f;
        state_.mapViewportDirty = true;
      }

      if (!compactLayout_ && !immersiveLayout_) {
        ImGui::SameLine();
        ImGui::TextDisabled(
            "RMB orbit | MMB pan | Wheel zoom");
      }

      ImGui::SetNextItemWidth(100.0f);

      int plane = static_cast<int>(state_.mapPlane);
      if (ImGui::SliderInt("Plane", &plane, 0, 3)) {
        state_.paintStroke.reset();
        state_.objectDrag.reset();
        state_.worldClick.reset();
        state_.worldEditor.gesture.cancel();
        state_.worldEditor.pendingStroke.reset();

        state_.mapPlane = static_cast<std::size_t>(plane);
        state_.mapViewportDirty = true;
        state_.selectedMapLocationOrdinal.reset();
        state_.selectedMapTile.reset();
        studio_.selection.clear();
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


      if (!state_.worldEditor.draftOpen) {
        static std::optional<std::uint16_t> attemptedRegion;

        const auto region =
            state_.activeMap->indexEntry.regionId;

        if (attemptedRegion != region ||
            ImGui::Button("Enable editing")) {

          attemptedRegion = region;

          try {
            openSelectedWorldDraft();
          } catch (const std::exception& error) {
            state_.worldEditor.status = error.what();
          }
        }
      }

    } else {
      ImGui::TextUnformatted(
          "Choose a map region to start building.");
    }

    state_.worldEditor.enabled = true;
    state_.worldEditor.brush.constrainHeight = true;
    if (compactLayout_ &&
        state_.studioTool != studio_.tool &&
        (studio_.tool == Tool::Sculpt ||
         studio_.tool == Tool::Paint)) {
      compactInspector_ = true;
      compactHierarchy_ = false;
    }

    state_.studioTool = studio_.tool;
    state_.paintMaterial = worldEditValue_;

    if (studio_.tool == Tool::Place &&
        !ImGui::GetIO().WantTextInput &&
        !ImGui::IsAnyItemActive() &&
        ImGui::IsKeyPressed(ImGuiKey_R, false)) {
      studio_.rotation = (studio_.rotation + 1) % 4;
    }

    state_.placementRotation = studio_.rotation;

    auto previewAsset = studio_.placementAsset;

    if (const auto* payload = ImGui::GetDragDropPayload()) {
      if (payload->IsDataType("ELFORGE_LOCATION") &&
          payload->DataSize == sizeof(std::uint16_t)) {
        std::uint16_t id;
        std::memcpy(&id, payload->Data, sizeof(id));
        previewAsset = id;
      }
    }

    if (state_.previewAsset != previewAsset) {
      state_.previewAsset = previewAsset;
      state_.placementPreview.reset();

      if (previewAsset) {
        try {
          const auto definition =
              assets_.locations.find(*previewAsset);

          if (definition) {
            eld::graphics::LocationAppearanceBuilder builder(
                assets_.models, modelLibrary_);

            state_.placementPreview = builder.build(
                *previewAsset, *definition, 10, 0);
          }
        } catch (const std::exception& error) {
          state_.worldEditor.status = error.what();
        }
      }
    }

    if (studio_.tool != Tool::Paint)
      state_.paintStroke.reset();

    updateWorldEditor();

  } else if (studio_.workspace == Workspace::Assets) {

    using ui::Icon;
    using ui::iconButton;
    if (iconButton("AssetCanvasBrowser", Icon::AssetGrid,
                   "Browse assets", ImVec2(32, 30), assetCanvasBrowser_))
      assetCanvasBrowser_ = !assetCanvasBrowser_;
    ImGui::SameLine();
    if (iconButton("AssetCanvasInspector", Icon::Info,
                   "Toggle asset properties", ImVec2(32, 30), assetCanvasInspector_))
      assetCanvasInspector_ = !assetCanvasInspector_;
    ImGui::SameLine();
    if (iconButton("AssetCanvasFocus", Icon::Focus,
                   "Hide panels / restore both", ImVec2(32, 30),
                   !assetCanvasBrowser_ && !assetCanvasInspector_)) {
      const bool hidden = !assetCanvasBrowser_ && !assetCanvasInspector_;
      assetCanvasBrowser_ = assetCanvasInspector_ = hidden;
    }
    if (advancedStudioControls) {
      ImGui::SameLine();
      using ui::Icon;
    using ui::iconButton;
    if (iconButton("AssetCanvasBrowser", Icon::AssetGrid,
                   "Browse assets", ImVec2(32, 30), assetCanvasBrowser_))
      assetCanvasBrowser_ = !assetCanvasBrowser_;
    ImGui::SameLine();
    if (iconButton("AssetCanvasInspector", Icon::Info,
                   "Toggle asset properties", ImVec2(32, 30), assetCanvasInspector_))
      assetCanvasInspector_ = !assetCanvasInspector_;
    ImGui::SameLine();
    if (iconButton("AssetCanvasFocus", Icon::Focus,
                   "Hide panels / restore both", ImVec2(32, 30),
                   !assetCanvasBrowser_ && !assetCanvasInspector_)) {
      const bool hidden = !assetCanvasBrowser_ && !assetCanvasInspector_;
      assetCanvasBrowser_ = assetCanvasInspector_ = hidden;
    }
    ImGui::SameLine();
    renderStudioAssetActions();
    }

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

  auto& navigationRatio = navigationRatio_;
  auto& inspectorRatio = inspectorRatio_;
  auto& libraryRatio = libraryRatio_;

  if (ImGui::BeginPopupContextWindow("StudioLayout")) {
    ImGui::TextUnformatted("Workspace layout");
    ImGui::SliderFloat("Hierarchy", &navigationRatio,
                       0.12f, 0.28f);
    ImGui::SliderFloat("Inspector", &inspectorRatio,
                       0.15f, 0.30f);
    ImGui::SliderFloat("Asset library", &libraryRatio,
                       0.20f, 0.45f);

    if (ImGui::Button("Reset layout")) {
      navigationRatio = 0.17f;
      inspectorRatio = 0.21f;
      libraryRatio = 0.32f;
    }

    ImGui::EndPopup();
  }


  const bool definitionCanvas = studio_.workspace == Workspace::Assets;
  const bool showNavigation = definitionCanvas ? assetCanvasBrowser_ :
      !world || !state_.activeMap ||
      studioRegionBrowser_ ||
      (!immersiveLayout_ &&
       (!compactLayout_ || compactHierarchy_));

  const float navigationWidth = showNavigation
      ? std::clamp(
          available.x * navigationRatio_,
          145.0f,
          compactLayout_ ? 220.0f : 380.0f)
      : 0.0f;

  const bool assetInspector =
      studio_.workspace == Workspace::Assets &&
      available.x > 620.0f;

  const bool showInspector =
      (assetInspector && assetCanvasInspector_) ||
      (world && !immersiveLayout_ &&
      (compactLayout_
          ? compactInspector_
          : studio_.inspector) &&
      available.x > 620.0f);

  const float inspectorWidth = showInspector
      ? std::clamp(
          available.x * inspectorRatio_,
          180.0f,
          compactLayout_ ? 260.0f : 420.0f)
      : 0.0f;

  const bool showToolRail =
      world && compactLayout_ &&
      !immersiveLayout_ && state_.activeMap;

  const float railWidth = showToolRail ? 38.0f : 0.0f;

  const float canvasWidth = std::max(
      120.0f,
      available.x
      - (showToolRail ? railWidth + spacing : 0.0f)
      - (showNavigation ? navigationWidth + spacing : 0.0f)
      - (showInspector ? inspectorWidth + spacing : 0.0f));

  const bool showLibrary =
      world && !immersiveLayout_ &&
      (compactLayout_
          ? compactLibrary_
          : studio_.assetLibrary) &&
      available.y > 250.0f;

  const float libraryHeight = showLibrary
      ? std::clamp(
          available.y * libraryRatio_,
          compactLayout_ ? 125.0f : 180.0f,
          compactLayout_ ? 190.0f : 440.0f)
      : 0.0f;

  const float height = std::max(
      100.0f,
      available.y -
      (showLibrary ? libraryHeight + spacing : 0.0f));

  if (showNavigation && world &&
      state_.activeMap && !studioRegionBrowser_) {
    ImGui::BeginChild(
        "StudioSceneHierarchy",
        ImVec2(navigationWidth, height),
        true);

    if (ImGui::Button("Open region...", ImVec2(-1, 0)))
      studioRegionBrowser_ = true;

    ImGui::Spacing();

    std::vector<eld::studio::SceneObject> objects;

    for (const auto location :
         state_.activeMap->region.locations()) {

      std::string name =
          "Object #" + std::to_string(location.ordinal);

      if (location.definition &&
          !location.definition->name.empty() &&
          location.definition->name != "null")
        name = location.definition->name;

      objects.push_back({
          location.ordinal,
          std::move(name),
          int(location.tile.plane)
      });
    }

    sceneHierarchy_.terrainVisible = state_.mapShowTerrain;
    sceneHierarchy_.objectsVisible = state_.mapShowLocs;

    const auto selected = sceneHierarchy_.render(
        state_.activeMap->indexEntry.regionId,
        int(state_.mapPlane),
        objects,
        state_.selectedMapLocationOrdinal);

    if (selected) {
      state_.selectedMapLocationOrdinal = selected;
      state_.selectedMapTile.reset();
      studio_.selection.clear();
      studio_.activate(Tool::Select);

      if (state_.worldEditor.draftOpen) {
        state_.worldClick = CacheExplorerState::WorldClick{
            state_.activeMap->indexEntry.regionId,
            state_.worldEditor.generation,
            Tool::Select,
            std::nullopt,
            selected
        };
      }
    }

    if (state_.mapShowTerrain !=
            sceneHierarchy_.terrainVisible ||
        state_.mapShowLocs !=
            sceneHierarchy_.objectsVisible) {

      state_.mapShowTerrain =
          sceneHierarchy_.terrainVisible;

      state_.mapShowLocs =
          sceneHierarchy_.objectsVisible;

      state_.mapViewportDirty = true;
    }

    ImGui::EndChild();

  } else if (showNavigation && world) {
    ImGui::BeginChild(
        "StudioRegionBrowser",
        ImVec2(navigationWidth, height),
        true);

    ImGui::TextUnformatted("OPEN WORLD REGION");

    if (state_.activeMap &&
        ImGui::Button("Return to scene", ImVec2(-1, 0)))
      studioRegionBrowser_ = false;

    ImGui::Separator();

    const auto previousRegion = state_.activeMap
        ? std::optional<std::uint16_t>(
            state_.activeMap->indexEntry.regionId)
        : std::nullopt;

    const auto remaining = ImGui::GetContentRegionAvail();

    treePanel_.render(
        state_, remaining.x, remaining.y);

    if (state_.activeMap &&
        previousRegion != state_.activeMap->indexEntry.regionId)
      studioRegionBrowser_ = false;

    ImGui::EndChild();

  } else if (showNavigation) {
    if (studio_.workspace == Workspace::Assets)
      assetBrowser_.render(
          state_, assetCatalogPath(), navigationWidth, height);
    else
      treePanel_.render(state_, navigationWidth, height);
  }


  if (showNavigation)
    ImGui::SameLine();

  if (showToolRail) {
    ImGui::BeginChild(
        "CompactWorldTools",
        ImVec2(railWidth, height), true);

    const auto tool = [&](const char* label,
                          Tool value,
                          const char* hint) {
      const bool active = studio_.tool == value;

      if (active)
        ImGui::PushStyleColor(
            ImGuiCol_Button,
            ImVec4(.25f,.45f,.34f,1));

      if (ImGui::Button(label, ImVec2(-1, 30))) {
        studio_.activate(value);
        state_.studioTool = value;
        state_.objectDrag.reset();
        state_.paintStroke.reset();
        state_.worldEditor.gesture.cancel();

        if (value == Tool::Sculpt ||
            value == Tool::Paint)
          compactInspector_ = true;

        if (value == Tool::Place &&
            !studio_.placementAsset)
          compactLibrary_ = true;
      }

      if (active)
        ImGui::PopStyleColor();

      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", hint);
    };

    tool("Q", Tool::Select, "Select [Q]");
    tool("W", Tool::Move, "Move [W]");
    tool("E", Tool::Rotate, "Rotate [E]");
    tool("P", Tool::Place, "Place [P]");
    tool("T", Tool::Sculpt, "Sculpt [T]");
    tool("B", Tool::Paint, "Paint [B]");
    tool("X", Tool::Erase, "Erase [X]");

    ImGui::EndChild();
    ImGui::SameLine();
  }

  state_.compactWorldCanvas =
      world && compactLayout_;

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

    if (assetInspector) {
      renderStudioAssetInspector();
    } else if (!state_.activeMap) {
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

          if (location.definition &&
              !location.definition->name.empty() &&
              location.definition->name != "null")
            ImGui::TextWrapped(
                "%s", location.definition->name.c_str());
          else
            ImGui::TextUnformatted("World object");

          ImGui::Spacing();
          ImGui::TextDisabled("TRANSFORM");
          ImGui::Separator();
          ImGui::Text("X: %d", int(location.tile.x));
          ImGui::Text("Y: %d", int(location.tile.y));
          ImGui::Text("Plane: %d", int(location.tile.plane));

          if (state_.worldEditor.draftOpen) {
            const auto action = [&](Tool tool) {
              state_.objectDrag.reset();
              state_.worldClick =
                  CacheExplorerState::WorldClick{
                      state_.activeMap->indexEntry.regionId,
                      state_.worldEditor.generation,
                      tool,
                      std::nullopt,
                      location.ordinal
                  };
            };

            ImGui::Spacing();

            int destination[2] = {
                int(location.tile.x),
                int(location.tile.y)
            };

            ImGui::PushID(int(location.ordinal));

            const auto origin =
                state_.activeMap->region.origin();

            ImGui::SetNextItemWidth(-1);

            ImGui::InputInt2(
                "##ObjectPosition", destination);

            if (ImGui::IsItemDeactivatedAfterEdit()) {
              const int x = destination[0] - origin.x;
              const int y = destination[1] - origin.y;

              if (eld::world::Terrain::contains({x, y})) {
                action(Tool::Move);
                state_.worldClick->tile = MapTileSelection{
                    state_.mapPlane, x, y
                };
              } else {
                state_.worldEditor.status =
                    "Position must be inside the current region";
              }
            }

            ImGui::PopID();

            if (ImGui::Button("Duplicate", ImVec2(-1, 0))) {
              const int x = int(location.tile.x) - origin.x;
              const int y = int(location.tile.y) - origin.y;

              if (x >= 0 && x < 64 && y >= 0 && y < 64) {
                action(Tool::Move);

                state_.worldClick->duplicate = true;
                state_.worldClick->tile = MapTileSelection{
                    state_.mapPlane,
                    x < 63 ? x + 1 : x - 1,
                    y
                };
              }
            }

            if (ImGui::Button(
                    "Rotate 90 degrees", ImVec2(-1, 0)))
              action(Tool::Rotate);

            if (ImGui::Button(
                    "Move object", ImVec2(-1, 0)))
              studio_.activate(Tool::Move);

            if (ImGui::Button(
                    "Delete object", ImVec2(-1, 0)))
              ImGui::OpenPopup("DeleteStudioObject");

            if (ImGui::BeginPopupModal(
                    "DeleteStudioObject", nullptr,
                    ImGuiWindowFlags_AlwaysAutoResize)) {

              ImGui::TextUnformatted(
                  "Remove the selected object?");

              if (ImGui::Button("Delete")) {
                action(Tool::Erase);
                ImGui::CloseCurrentPopup();
              }

              ImGui::SameLine();

              if (ImGui::Button("Cancel"))
                ImGui::CloseCurrentPopup();

              ImGui::EndPopup();
            }
          }

          if (studio_.diagnostics && !studio_.selection.empty()) {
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
        case Tool::Sculpt: {
          auto& brush = state_.worldEditor.brush;

          const char* falloffs[] = {
              "Constant", "Linear", "Smooth"
          };

          int falloff = int(brush.falloff);

          if (ImGui::Combo("Falloff", &falloff, falloffs, 3))
            brush.falloff =
                static_cast<forge::TerrainFalloff>(falloff);

          if (state_.worldEditor.tool ==
                  WorldEditorTool::Flatten) {
            int height = brush.flattenTicks.value_or(16);

            if (ImGui::InputInt("Target height", &height))
              brush.flattenTicks = height;
          }

          ImGui::TextWrapped(
              "Click and drag to sculpt terrain.");

          break;
        }
        case Tool::Paint: {
          ImGui::SetNextItemWidth(-1);
          ImGui::SliderInt(
              "Brush radius", &state_.paintRadius, 1, 8);

          ImGui::TextUnformatted("Ground materials");

          ImGui::BeginChild(
              "StudioMaterials", ImVec2(0, 200), true);

          const int columns = std::max(
              1, int(ImGui::GetContentRegionAvail().x / 34));

          int index = 0;

          for (const auto id : assets_.floors.listIds()) {
            if (id >= 255)
              continue;

            try {
              const auto floor = assets_.floors.find(id);

              if (!floor || floor->overlay || !floor->rgb)
                continue;

              if (index++ % columns != 0)
                ImGui::SameLine();

              const auto rgb = *floor->rgb;

              const ImVec4 color{
                  float((rgb >> 16) & 255) / 255,
                  float((rgb >> 8) & 255) / 255,
                  float(rgb & 255) / 255,
                  1.0f
              };

              ImGui::PushID(int(id));

              if (ImGui::ColorButton(
                      "##Material", color,
                      ImGuiColorEditFlags_NoTooltip,
                      ImVec2(26, 26))) {
                worldEditValue_ = int(id) + 1;
              }

              if (ImGui::IsItemHovered())
                ImGui::SetTooltip(
                    "%s (material %u)",
                    floor->name.empty()
                        ? "Ground" : floor->name.c_str(),
                    unsigned(id + 1));

              if (worldEditValue_ == int(id) + 1)
                ImGui::GetWindowDrawList()->AddRect(
                    ImGui::GetItemRectMin(),
                    ImGui::GetItemRectMax(),
                    IM_COL32(255,255,255,255),
                    2.0f, 0, 2.0f);

              ImGui::PopID();

            } catch (const std::exception&) {
              continue;
            }
          }

          ImGui::EndChild();

          if (ImGui::Button("Clear material", ImVec2(-1, 0)))
            worldEditValue_ = 0;

          ImGui::TextWrapped(
              "Choose a material, then drag across the ground.");
          break;
        }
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
      {
        std::snprintf(filter.InputBuf,
                      sizeof(filter.InputBuf),
                      "%s", "tree");
        filter.Build();
      }

    ImGui::SameLine();

    if (ImGui::Button("Rocks"))
      {
        std::snprintf(filter.InputBuf,
                      sizeof(filter.InputBuf),
                      "%s", "rock");
        filter.Build();
      }

    ImGui::SameLine();

    if (ImGui::Button("Furniture"))
      {
        std::snprintf(filter.InputBuf,
                      sizeof(filter.InputBuf),
                      "%s", "chair,table,bench");
        filter.Build();
      }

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
      clearAssetThumbnails();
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

    const float cardWidth =
        compactLayout_ ? 88.0f : 126.0f;
    const float cardHeight =
        compactLayout_ ? 100.0f : 150.0f;
    const int columns = std::max(
        1, int(ImGui::GetContentRegionAvail().x /
               (cardWidth + spacing)));

    ImGuiListClipper clipper;
    clipper.Begin(
        int((matches.size() + columns - 1) / columns),
        cardHeight + ImGui::GetStyle().ItemSpacing.y);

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


          const auto position = ImGui::GetCursorScreenPos();

          const bool clicked = ImGui::Button(
              "##AssetCard",
              ImVec2(cardWidth, cardHeight));

          const bool hovered = ImGui::IsItemHovered();

          if (ImGui::BeginDragDropSource()) {
            ImGui::SetDragDropPayload(
                "ELFORGE_LOCATION",
                &asset.id, sizeof(asset.id));

            ImGui::TextUnformatted(asset.name.c_str());

            if (auto* preview = assetThumbnail(asset.id))
              ImGui::Image(
                  (ImTextureID)(std::intptr_t)preview,
                  ImVec2(96, 96));

            ImGui::EndDragDropSource();
          }

          auto* draw = ImGui::GetWindowDrawList();

          const ImVec2 imageMin{
              position.x + 7.0f,
              position.y + 7.0f
          };

          const ImVec2 imageMax{
              position.x + cardWidth - 7.0f,
              position.y + cardHeight - 31.0f
          };

          draw->AddRectFilled(
              imageMin, imageMax,
              IM_COL32(30,35,42,255), 4.0f);

          if (auto* texture = assetThumbnail(asset.id)) {
            draw->AddImage(
                (ImTextureID)(std::intptr_t)texture,
                imageMin, imageMax);
          } else {
            draw->AddText(
                ImVec2(position.x + 12, position.y + 50),
                IM_COL32(140,150,160,255),
                thumbnails_.contains({
                    eld::asset::AssetKind::Location, asset.id})
                    ? "No preview"
                    : "Loading...");
          }

          draw->PushClipRect(
              position,
              ImVec2(position.x + cardWidth,
                     position.y + cardHeight),
              true);

          draw->AddText(
              ImVec2(position.x + 8, position.y + cardHeight - 24),
              IM_COL32(225,230,235,255),
              asset.name.c_str());

          draw->PopClipRect();

          if (selected) {
            draw->AddRect(
                position,
                ImVec2(position.x + cardWidth,
                       position.y + cardHeight),
                IM_COL32(105,190,145,255),
                4.0f);
          }

          if (clicked) {
            studio_.placementAsset = asset.id;
            studio_.activate(Tool::Place);

            if (compactLayout_)
              compactLibrary_ = false;

            state_.worldClick.reset();
            state_.objectDrag.reset();
            state_.worldEditor.gesture.cancel();
            state_.worldEditor.pendingStroke.reset();
          }

          if (selected)
            ImGui::PopStyleColor();

          if (hovered)
            ImGui::SetTooltip(
                "%s\nAsset #%u\nFootprint: %d x %d\nClick to place",
                asset.name.c_str(),
                unsigned(asset.id),
                asset.width, asset.length);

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

  if (studio_.workspace == Workspace::Assets) {
    renderImageForge();
    renderDefinitionForge();
    renderAnimationForge();
    renderModelForge();
  }

  if (studio_.workspace == Workspace::Gameplay)
    renderDefinitionForge();


}

} // namespace eld::elforge
