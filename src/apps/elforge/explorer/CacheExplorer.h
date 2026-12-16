#pragma once

#include "world/WorldSession.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include <string>

#include <SDL3/SDL.h>

#include "cache/Cache.h"
#include "metadata/RegionIndex.h"
#include "region/RegionStore.h"
#include "midi/MidiStore.h"
#include "midi/MidiPlayer.h"

#include "graphics/animation/AnimationLibrary.h"
#include "animation/FrameStore.h"
#include "graphics/animation/AnimationPlayer.h"
#include "animation/AnimationPresentationCatalog.h"
#include "graphics/animation/ModelAnimator.h"
#include "assets/model/Model.h"

#include "explorer/CacheExplorerState.h"
#include "explorer/tree/CacheTreeBuilder.h"
#include "appearance/ItemAppearanceBuilder.h"

#include "explorer/tree/CacheTreePanel.h"
#include "inspection/AssetDetailsPanel.h"
#include "viewport/ViewportPanel.h"

#include "archive/Archive.h"
#include "definition/floor/FloorStore.h"
#include "font/FontStore.h"
#include "definition/identity_kit/IdentityKitStore.h"
#include "widget/WidgetStore.h"
#include "definition/item/ItemStore.h"
#include "definition/location/LocationStore.h"
#include "definition/message/MessageStore.h"
#include "definition/message_animation/MessageAnimationStore.h"
#include "model/ModelStore.h"
#include "definition/npc/NpcStore.h"
#include "definition/parameter/ParameterStore.h"
#include "definition/sequence/SequenceStore.h"
#include "animation/AnimationLibrary.h"
#include "definition/spot_animation/SpotAnimationStore.h"
#include "image/sprite/SpriteStore.h"
#include "image/texture/TextureStore.h"
#include "image/title/TitleStore.h"
#include "definition/varbit/VarbitStore.h"
#include "definition/varp/VarpStore.h"

#include "model/ModelLibrary.h"
#include "texture/TextureLibrary.h"
#include "animation/FrameSession.h"
#include "image/ImageSession.h"
#include "definition/DefinitionSession.h"
#include "model/ModelSession.h"


namespace eld::elforge {

class CacheExplorer {
public:
  CacheExplorer();

  bool initialize();
  void shutdown();

  void handleEvent(const SDL_Event &event);

  void update();
  void renderUi();

  void prepareViewport(SDL_Renderer *renderer);

  void renderViewport(SDL_Renderer *renderer);

private:
  void handleSelectionChanged();
  void renderImageForge();
  void renderDefinitionForge();
  void renderAnimationForge();
  void renderModelForge();
  void renderWorldForge();
  void resetAnimationView();

  void startAnimationView(const std::optional<std::uint16_t> &sequenceId);

  void rebuildAnimationFrame();

  void rebuildAnimationPreviewUses();

  bool activateAnimationPreviewUse(std::size_t previewIndex);

  void selectNextNpcWithProjectile();

  void selectNextWearableItem();

  void renderNpcAnimationControls();
  void renderItemAnimationControls();
  void renderLocationAnimationControls();
  void renderSpotAnimationControls();
  void renderAnimationControls();
  void renderAnimationPlayerHud();
  void clearNpcActionView();

  void startNpcActionView(
      const eld::animation::presentation::AnimationBinding &binding);

  void startItemActionView(
      const eld::animation::presentation::AnimationBinding &binding);

  void appendActionEffects(
      const eld::animation::presentation::AnimationBinding &binding);

  void showItemInventoryView();

  void showItemEquippedView(eld::graphics::AppearanceGender gender);

  void rebuildNpcActionEffect(std::size_t effectIndex);

  void updateNpcActionEffects(std::uint64_t deltaMilliseconds);

  void ensureActionTargetMarker();
  void ensureActionGrid();

  bool placeActionTargetFromViewport(float mouseX, float mouseY);

  void faceNpcTowardActionTarget();

  void renderManualNpcActionComposer();

  eld::cache::Cache cache_;
  eld::assets::region::RegionStore regions_;
  eld::assets::metadata::RegionIndex mapIndex_;
  eld::midi::MidiStore midiStore_;
  bool explorerPanelOpen_ = true;

  eld::audio::MidiPlayer midiPlayer_;

  eld::assets::animation::FrameStore frameStore_;
  eld::graphics::AnimationPlayer animationPlayer_;
  std::optional<std::uint16_t> animationSequenceId_;
  eld::graphics::ModelAnimator modelAnimator_;

  enum class AnimationTargetKind { None, Npc, Item, Location, SpotAnimation };

  eld::animation::presentation::AnimationPresentationCatalog
      animationPresentationCatalog_;

  AnimationTargetKind animationTargetKind_ = AnimationTargetKind::None;

  struct NpcActionEffectState {
    eld::animation::presentation::AnimationEffectBinding binding;
    eld::spot_animation::SpotAnimationDefinition definition;
    eld::assets::model::Model sourceMesh;

    std::unique_ptr<eld::graphics::AnimationPlayer> player;

    std::shared_ptr<const eld::render::RenderModel> model;

    std::uint64_t elapsedMilliseconds = 0;
  };

  std::vector<NpcActionEffectState> npcActionEffects_;

  std::optional<eld::animation::presentation::AnimationBinding>
      activeNpcAction_;

  std::optional<eld::animation::presentation::AnimationBinding>
      activeItemAction_;

  enum class ItemViewMode : std::uint8_t {
    Inventory,
    MaleEquipped,
    FemaleEquipped
  };

  ItemViewMode itemViewMode_ = ItemViewMode::Inventory;

  std::shared_ptr<const eld::render::RenderModel> actionTargetModel_;

  std::shared_ptr<const eld::render::RenderModel> actionGridModel_;

  eld::math::Vec3 actionTargetWorld_{220.0f, 0.0f, 0.0f};

  bool showActionGrid_ = false;
  bool placeActionTargetOnClick_ = false;

  bool lockNpcFacingToActionTarget_ = true;

  float actionViewArcHeight_ = 70.0f;
  float actionViewSourceHeight_ = 60.0f;

  eld::animation::presentation::AnimationAction manualActionAction_ =
      eld::animation::presentation::AnimationAction::Attack;

  int manualActionSequenceId_ = -1;
  int manualActionSpotAnimationId_ = -1;
  bool manualActionProjectile_ = true;
  int manualActionDelayMilliseconds_ = 0;
  int manualActionDurationMilliseconds_ = 700;

  std::optional<eld::assets::model::Model> animationSource_;

  std::map<std::pair<std::optional<std::uint16_t>, std::size_t>, std::shared_ptr<const eld::render::RenderModel>>
      animationModels_;

  std::uint64_t lastAnimationUpdateMs_ = 0;

  eld::assets::image::TextureStore textureStore_;
  eld::assets::model::ModelStore modelStore_;
  eld::assets::image::SpriteStore titleSpriteStore_;
  eld::assets::image::SpriteStore mediaSpriteStore_;
  eld::assets::image::TitleStore titleStore_;
  eld::font::FontStore titleFontStore_;
  std::shared_ptr<const eld::archive::Archive> definitionSnapshot_;
  eld::floor::FloorStore floorStore_;
  eld::identity_kit::IdentityKitStore identityKitStore_;
  eld::location::LocationStore locationStore_;
  eld::npc::NpcStore npcStore_;
  eld::item::ItemStore itemStore_;
  eld::sequence::SequenceStore sequenceStore_;
  eld::graphics::AnimationLibrary animationLibrary_;
  eld::spot_animation::SpotAnimationStore spotAnimationStore_;
  eld::varp::VarpStore varpStore_;
  eld::varbit::VarbitStore varbitStore_;
  eld::parameter::ParameterStore parameterStore_;
  eld::message::MessageStore messageStore_;
  eld::message_animation::MessageAnimationStore messageAnimationStore_;
  eld::interface::WidgetStore widgetStore_;

  eld::graphics::TextureLibrary textureLibrary_;

  eld::graphics::ModelLibrary modelLibrary_;

  CacheExplorerState state_;
  CacheTreeBuilder treeBuilder_;

  CacheTreePanel treePanel_;
  ViewportPanel viewportPanel_;
  AssetDetailsPanel detailsPanel_;

  std::unique_ptr<eld::forge::ImageSession> imageSession_;
  std::array<char, 512> imageRecipePath_{};
  std::array<char, 512> imageExportPath_{};
  std::array<int, 4> imageSelectionBounds_{0, 0, 1, 1};
  std::array<float, 4> imageFillColour_{1, 1, 1, 1};
  float imageBrightness_ = 0;
  int imagePreviewKind_ = 1;
  bool definitionForgeOpen_ = false;
  int definitionNewFamily_ = 0;
  std::array<char, 1024> definitionRecipePath_{};
  std::vector<char> definitionFields_;
  std::string definitionForgeStatus_;
  std::unique_ptr<eld::forge::DefinitionSession> definitionSession_;
  bool imageForgeOpen_ = false;
  bool animationForgeOpen_ = false;
  std::unique_ptr<eld::forge::animation::FrameSession> animationSession_;
  std::array<char, 512> animationRecipePath_{};
  std::string animationForgeStatus_;
  bool imageQuantize_ = false;
  std::string imageForgeStatus_;
  std::unique_ptr<eld::forge::ModelSession> modelSession_;
  std::optional<eld::forge::ModelAnimationPreview> modelAnimationPreview_;
  std::size_t modelAnimationClip_ = 0;
  std::array<char, 512> modelRecipePath_{};
  bool worldForgeOpen_ = false;
  bool isolatedWorldCopy_ = false;
  std::unique_ptr<eld::forge::WorldSession> worldSession_;
  std::string worldForgeStatus_;
  std::array<char, 1024> worldRecipePath_{};
  std::array<int, 4> worldEditArea_{0, 0, 1, 1};
  int worldEditOperation_ = 0;
  int worldEditValue_ = 1;
  int worldEditDefinition_ = 0;
  int worldEditTurn_ = 0;
  std::array<int, 2> worldTranslation_{};

  bool modelForgeOpen_ = false;
  bool modelQuantize_ = false;
  std::string modelForgeStatus_;
  std::string lastSelectedKey_;
};

} // namespace eld::elforge
