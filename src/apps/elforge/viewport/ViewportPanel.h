#pragma once

#include <SDL3/SDL.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>

#include "render/scene/Pose.h"
#include "viewport/ViewportSurface.h"
#include "viewport/NpcSurfacePreview.h"
#include "viewport/ViewportWorkspaceRouter.h"
#include "views/map/MapViewPanel.h"
#include "viewport/OpenGLViewportSurface.h"
#include "views/midi/MidiView.h"
#include "views/midi/MidiViewPanel.h"

namespace eld::audio {
class MidiPlayer;
}

namespace eld::graphics {
class ModelLibrary;
}

namespace eld::interface {
class WidgetStore;
}

namespace eld::assets::image {
class SpriteStore;
}

namespace eld::elforge {

struct CacheExplorerState;

class ViewportPanel {
public:
  std::function<void()> explorerHeaderAction;
  std::function<void(ImVec2, ImVec2)> explorerCanvasAction;

  void shutdown();
  const TextureViewOptions& textureOptions() const { return workspaceRouter_.textureOptions(); }
  void setTextureOptions(const TextureViewOptions& options) { workspaceRouter_.setTextureOptions(options); }
  const ModelViewOptions& modelOptions() const { return workspaceRouter_.modelOptions(); }
  void setModelOptions(const ModelViewOptions& options) { workspaceRouter_.setModelOptions(options); }

  void render(CacheExplorerState &state, float width, float height,
              eld::audio::MidiPlayer &midiPlayer,
              const std::function<void()> &renderAnimationControls);

  void prepareViewport(
      SDL_Renderer *renderer,
      CacheExplorerState &state);

  void renderViewport(
      SDL_Renderer *renderer,
      CacheExplorerState &state,
      eld::graphics::ModelLibrary &modelLibrary,
      const eld::interface::WidgetStore &interfaces,
      eld::assets::image::SpriteStore &interfaceSprites);

private:
  ViewportSurface viewportSurface_;
  NpcSurfacePreview npcPreview_;
  std::weak_ptr<const render::RenderModel> npcDisplayedModel_;
  std::weak_ptr<const render::Pose> npcDisplayedPose_;
  std::string npcDisplayedKey_;
  std::optional<std::uint64_t> npcDisplayedRevision_;

  SDL_Renderer *viewportRenderer_ = nullptr;

  ViewportWorkspaceRouter workspaceRouter_;
  OpenGLViewportSurface glViewportSurface_;
  bool animationPreviewReady_ = false;
  MapViewPanel mapViewPanel_;

  MidiView midiView_;
  MidiViewPanel midiViewPanel_;
};

} // namespace eld::elforge
