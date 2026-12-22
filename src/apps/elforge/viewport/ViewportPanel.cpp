#include "viewport/ViewportPanel.h"
#include "viewport/ViewerCamera.h"
#include "authoring/transform/TransformGesture.h"

#include "sprite/SpriteBuilder.h"
#include "ui/ElForgeTheme.h"
#include "ui/IconButton.h"
#include "ui/WorkspaceUi.h"
#include "views/animation/AnimationViewPanel.h"

#include <algorithm>
#include <set>
#include "render/scene/Pose.h"
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <exception>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include <imgui.h>

#include "midi/MidiPlayer.h"

#include "math/Mat4.h"
#include "math/Vec3.h"
#include "math/Vec4.h"
#include "render/camera/Projection.h"
#include "render/scene/Transform.h"
#include "render/picking/ScenePicker.h"
#include "model/ModelPicking.h"
#include <map>
#include "render/picking/SceneRay.h"

#include "explorer/CacheExplorerState.h"
#include "views/interface/InterfaceView.h"

#include "widget/WidgetStore.h"
#include "model/ModelLibrary.h"
#include "image/sprite/SpriteStore.h"

#include "render/backend/software/SoftwareRenderer.h"

namespace eld::elforge {

namespace {

constexpr int InterfaceModelRenderTargetSize = 512;
constexpr int DebugFontWidth = 8;
constexpr int DebugFontHeight = 8;

struct PixelSize {
  int width = 1;
  int height = 1;
};

struct SpriteRef {
  std::string group;
  std::uint16_t frame = 0;
};

struct SpriteTexture {
  SDL_Texture *texture = nullptr;
  int width = 0;
  int height = 0;
};

PixelSize widgetPixelSize(const eld::interface::WidgetDefinition &widget) {
  const auto [width,height] = InterfaceView::viewSize(widget);
  return {width,height};
}

std::vector<std::string> splitText(const std::string &text) {
  std::vector<std::string> lines;
  std::string current;

  for (std::size_t index = 0; index < text.size(); ++index) {
    if (text[index] == '\\' && index + 1 < text.size() &&
        text[index + 1] == 'n') {
      lines.push_back(current);

      current.clear();
      ++index;

      continue;
    }

    if (text[index] == '\n') {
      lines.push_back(current);

      current.clear();

      continue;
    }

    current.push_back(text[index]);
  }

  lines.push_back(current);

  return lines;
}

void setInterfaceDrawColor(SDL_Renderer *renderer, std::uint32_t color,
                           std::uint8_t opacity = 0) {
  const std::uint8_t red = static_cast<std::uint8_t>((color >> 16) & 0xFF);

  const std::uint8_t green = static_cast<std::uint8_t>((color >> 8) & 0xFF);

  const std::uint8_t blue = static_cast<std::uint8_t>(color & 0xFF);

  const std::uint8_t alpha =
      opacity == 0 ? 255
                   : static_cast<std::uint8_t>(
                         std::clamp(256 - static_cast<int>(opacity), 0, 255));

  SDL_SetRenderDrawColor(renderer, red, green, blue, alpha);
}

std::optional<SDL_Rect> intersectRects(const SDL_Rect &left,
                                       const SDL_Rect &right) {
  const int x1 = std::max(left.x, right.x);

  const int y1 = std::max(left.y, right.y);

  const int x2 = std::min(left.x + left.w, right.x + right.w);

  const int y2 = std::min(left.y + left.h, right.y + right.h);

  if (x2 <= x1 || y2 <= y1) {
    return std::nullopt;
  }

  return SDL_Rect{x1, y1, x2 - x1, y2 - y1};
}

std::string trim(std::string value) {
  while (!value.empty() &&
         std::isspace(static_cast<unsigned char>(value.front()))) {
    value.erase(value.begin());
  }

  while (!value.empty() &&
         std::isspace(static_cast<unsigned char>(value.back()))) {
    value.pop_back();
  }

  return value;
}

bool endsWith(const std::string &value, const std::string &suffix) {
  return value.size() >= suffix.size() &&
         value.compare(value.size() - suffix.size(), suffix.size(), suffix) ==
             0;
}

std::string spriteGroupName(std::string group) {
  group = trim(std::move(group));

  if (group.empty() || endsWith(group, ".dat")) {
    return group;
  }

  return group + ".dat";
}

std::optional<SpriteRef> parseSpriteRef(const std::string &text) {
  if (text.empty()) {
    return std::nullopt;
  }

  SpriteRef ref;

  const std::size_t comma = text.find(',');

  if (comma == std::string::npos) {
    ref.group = spriteGroupName(text);
  } else {
    ref.group = spriteGroupName(text.substr(0, comma));

    try {
      const std::string frameText = trim(text.substr(comma + 1));

      if (!frameText.empty()) {
        const int frame = std::stoi(frameText);

        if (frame < 0 || frame > std::numeric_limits<std::uint16_t>::max()) {
          return std::nullopt;
        }

        ref.frame = static_cast<std::uint16_t>(frame);
      }
    } catch (const std::exception &) {
      return std::nullopt;
    }
  }

  if (ref.group.empty()) {
    return std::nullopt;
  }

  return ref;
}

std::string spriteKey(const SpriteRef &ref) {
  return ref.group + "," + std::to_string(ref.frame);
}

class InterfaceSpriteCache {
public:
  InterfaceSpriteCache(SDL_Renderer *renderer,
                       eld::assets::image::SpriteStore &repository)
      : renderer_(renderer), repository_(repository) {}

  ~InterfaceSpriteCache() {
    for (auto &[key, texture] : textures_) {
      (void)key;

      if (texture.texture != nullptr) {
        SDL_DestroyTexture(texture.texture);
      }
    }
  }

  SpriteTexture *find(const std::string &spriteText) {
    const std::optional<SpriteRef> ref = parseSpriteRef(spriteText);

    if (!ref.has_value()) {
      return nullptr;
    }

    const std::string key = spriteKey(*ref);

    if (auto found = textures_.find(key); found != textures_.end()) {
      return &found->second;
    }

    SpriteTexture texture;
    try {
      if (const auto sprite = repository_.find(ref->group, ref->frame))
        texture = makeTexture(eld::graphics::SpriteBuilder{}.build(*sprite, ref->frame));
    } catch (const std::exception &) {
      // A broken sprite reference must leave the remaining layout visible.
    }
    if (!texture.texture) missing_ = true;
    return &textures_.emplace(key, texture).first->second;
  }

  bool missing() const {
    return missing_;
  }

private:
  SpriteTexture makeTexture(const eld::graphics::RgbaImage &image) const {

    SDL_Texture *texture =
        SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_RGBA32,
                          SDL_TEXTUREACCESS_STATIC, image.width, image.height);

    if (texture == nullptr) {
      return {};
    }

    SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND);

    SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_NEAREST);

    if (!SDL_UpdateTexture(
            texture, nullptr, image.bytes().data(),
            static_cast<int>(image.width * 4))) {
      SDL_DestroyTexture(texture);

      return {};
    }

    return {texture, static_cast<int>(image.width),
            static_cast<int>(image.height)};
  }

  SDL_Renderer *renderer_ = nullptr;

  eld::assets::image::SpriteStore &repository_;

  std::unordered_map<std::string, SpriteTexture> textures_;
  bool missing_ = false;
};

enum class GizmoAxis : int { None = -1, X = 0, Y = 1, Z = 2 };

struct ViewportEditorInteraction {
  GizmoAxis activeAxis = GizmoAxis::None;
  bool draggingGizmo = false;
};

ViewportEditorInteraction editorInteraction;

struct ProjectedPoint {
  ImVec2 screen;
  float depth = 0.0f;
  bool valid = false;
};

bool mouseInside(const ImVec2 &mouse, const ImVec2 &position,
                 const ImVec2 &size) {
  return mouse.x >= position.x && mouse.y >= position.y &&
         mouse.x < position.x + size.x && mouse.y < position.y + size.y;
}

float distanceToSegment(const ImVec2 &point, const ImVec2 &a, const ImVec2 &b) {
  const float abX = b.x - a.x;
  const float abY = b.y - a.y;

  const float lengthSquared = abX * abX + abY * abY;

  if (lengthSquared <= 0.0001f) {
    const float dx = point.x - a.x;
    const float dy = point.y - a.y;

    return std::sqrt(dx * dx + dy * dy);
  }

  float t = ((point.x - a.x) * abX + (point.y - a.y) * abY) / lengthSquared;

  t = std::clamp(t, 0.0f, 1.0f);

  const float closestX = a.x + abX * t;

  const float closestY = a.y + abY * t;

  const float dx = point.x - closestX;

  const float dy = point.y - closestY;

  return std::sqrt(dx * dx + dy * dy);
}

ProjectedPoint projectWorld(const CacheExplorerState &state,
                            const ImVec2 &viewportPosition,
                            const eld::math::Vec3 &world) {
  eld::render::Camera camera = state.camera;

  camera.viewportWidth =
      static_cast<std::uint32_t>(std::max(state.viewportWidth, 1));

  camera.viewportHeight =
      static_cast<std::uint32_t>(std::max(state.viewportHeight, 1));

  const eld::math::Mat4 view = eld::render::buildViewMatrix(camera);

  const eld::math::Mat4 projection = eld::render::buildProjectionMatrix(camera);

  const eld::render::ScreenPoint point =
      eld::render::projectPoint(world, view, projection, camera);

  ProjectedPoint result;
  result.screen = {viewportPosition.x + point.x, viewportPosition.y + point.y};

  result.depth = point.depth;

  result.valid = std::isfinite(point.x) && std::isfinite(point.y) &&
                 std::isfinite(point.depth) &&
                 point.depth >= camera.nearPlane &&
                 point.depth <= camera.farPlane;

  return result;
}

eld::math::Mat4 rotationMatrix(const eld::render::Transform &transform) {
  return eld::math::Mat4::rotationX(transform.rotation.x) *
         eld::math::Mat4::rotationY(transform.rotation.y) *
         eld::math::Mat4::rotationZ(transform.rotation.z);
}

eld::math::Vec3 rotateDirection(const eld::render::Transform &transform,
                                const eld::math::Vec3 &direction) {
  const eld::math::Vec4 transformed = rotationMatrix(transform).transform(
      {direction.x, direction.y, direction.z, 0.0f});

  return eld::math::Vec3{transformed.x, transformed.y, transformed.z}
      .normalized();
}

eld::math::Vec3 axisDirection(const eld::render::Transform &transform,
                              GizmoAxis axis) {
  switch (axis) {
  case GizmoAxis::X:
    return rotateDirection(transform, {1.0f, 0.0f, 0.0f});

  case GizmoAxis::Y:
    return rotateDirection(transform, {0.0f, 1.0f, 0.0f});

  case GizmoAxis::Z:
    return rotateDirection(transform, {0.0f, 0.0f, 1.0f});

  case GizmoAxis::None:
    break;
  }

  return {};
}

ImU32 axisColor(GizmoAxis axis, bool active) {
  if (active) {
    return IM_COL32(255, 220, 80, 255);
  }

  switch (axis) {
  case GizmoAxis::X:
    return IM_COL32(235, 80, 80, 255);

  case GizmoAxis::Y:
    return IM_COL32(90, 220, 100, 255);

  case GizmoAxis::Z:
    return IM_COL32(80, 150, 245, 255);

  case GizmoAxis::None:
    break;
  }

  return IM_COL32_WHITE;
}

float worldUnitsPerPixel(const CacheExplorerState &state, float depth) {
  const float safeDepth = std::max(std::abs(depth), 1.0f);

  const float height = static_cast<float>(std::max(state.viewportHeight, 1));

  return 2.0f * safeDepth * std::tan(state.camera.verticalFov * 0.5f) / height;
}

void drawEditorGrid(CacheExplorerState &state, const ImVec2 &viewportPosition,
                    ImDrawList *drawList) {
  if (!state.showEditorGrid || !state.activeRenderModel) {
    return;
  }

  const eld::math::Mat4 model = eld::math::Mat4::identity();

  constexpr int HalfLines = 10;
  constexpr float Spacing = 50.0f;

  constexpr float Extent = HalfLines * Spacing;

  const auto &major = ui::themePalette().gridMajor;

  const auto &minor = ui::themePalette().gridMinor;

  const ImU32 majorColor = IM_COL32(major[0], major[1], major[2], major[3]);

  const ImU32 minorColor = IM_COL32(minor[0], minor[1], minor[2], minor[3]);

  for (int line = -HalfLines; line <= HalfLines; ++line) {
    const float offset = static_cast<float>(line) * Spacing;

    const eld::math::Vec3 xStart =
        model.transformPoint({-Extent, 0.0f, offset});

    const eld::math::Vec3 xEnd = model.transformPoint({Extent, 0.0f, offset});

    const eld::math::Vec3 zStart =
        model.transformPoint({offset, 0.0f, -Extent});

    const eld::math::Vec3 zEnd = model.transformPoint({offset, 0.0f, Extent});

    const ProjectedPoint px0 = projectWorld(state, viewportPosition, xStart);

    const ProjectedPoint px1 = projectWorld(state, viewportPosition, xEnd);

    const ProjectedPoint pz0 = projectWorld(state, viewportPosition, zStart);

    const ProjectedPoint pz1 = projectWorld(state, viewportPosition, zEnd);

    const ImU32 lineColor = line == 0 ? majorColor : minorColor;

    const float thickness = line == 0 ? 1.25f : 0.8f;

    if (px0.valid && px1.valid) {
      drawList->AddLine(px0.screen, px1.screen, lineColor, thickness);
    }

    if (pz0.valid && pz1.valid) {
      drawList->AddLine(pz0.screen, pz1.screen, lineColor, thickness);
    }
  }
}

GizmoAxis closestLinearAxis(CacheExplorerState &state,
                            const ImVec2 &viewportPosition, const ImVec2 &mouse,
                            float axisLengthWorld,
                            std::array<ProjectedPoint, 3> &endpoints,
                            ProjectedPoint &origin) {
  origin = projectWorld(state, viewportPosition, state.modelTransform.position);

  if (!origin.valid) {
    return GizmoAxis::None;
  }

  float closestDistance = 10.0f;

  GizmoAxis closest = GizmoAxis::None;

  for (int axisIndex = 0; axisIndex < 3; ++axisIndex) {
    const GizmoAxis axis = static_cast<GizmoAxis>(axisIndex);

    const eld::math::Vec3 direction = axisDirection(state.modelTransform, axis);

    endpoints[static_cast<std::size_t>(axisIndex)] = projectWorld(
        state, viewportPosition,
        state.modelTransform.position + direction * axisLengthWorld);

    const ProjectedPoint &endpoint =
        endpoints[static_cast<std::size_t>(axisIndex)];

    if (!endpoint.valid) {
      continue;
    }

    const float distance =
        distanceToSegment(mouse, origin.screen, endpoint.screen);

    if (distance < closestDistance) {
      closestDistance = distance;

      closest = axis;
    }
  }

  return closest;
}

void drawLinearGizmo(CacheExplorerState &state, const ImVec2 &viewportPosition,
                     ImDrawList *drawList, bool scaleMode) {
  const ImVec2 mouse = ImGui::GetIO().MousePos;

  const ProjectedPoint originProbe =
      projectWorld(state, viewportPosition, state.modelTransform.position);

  if (!originProbe.valid) {
    return;
  }

  const float axisLengthWorld =
      worldUnitsPerPixel(state, originProbe.depth) * 78.0f;

  std::array<ProjectedPoint, 3> endpoints;

  ProjectedPoint origin;

  const GizmoAxis hovered = closestLinearAxis(
      state, viewportPosition, mouse, axisLengthWorld, endpoints, origin);

  for (int axisIndex = 0; axisIndex < 3; ++axisIndex) {
    const GizmoAxis axis = static_cast<GizmoAxis>(axisIndex);

    const ProjectedPoint &endpoint =
        endpoints[static_cast<std::size_t>(axisIndex)];

    if (!endpoint.valid) {
      continue;
    }

    const bool active = editorInteraction.activeAxis == axis ||
                        (!editorInteraction.draggingGizmo && hovered == axis);

    drawList->AddLine(origin.screen, endpoint.screen, axisColor(axis, active),
                      active ? 4.0f : 3.0f);

    if (scaleMode) {
      drawList->AddRectFilled(
          {endpoint.screen.x - 5.0f, endpoint.screen.y - 5.0f},
          {endpoint.screen.x + 5.0f, endpoint.screen.y + 5.0f},
          axisColor(axis, active));
    } else {
      drawList->AddCircleFilled(endpoint.screen, 5.0f, axisColor(axis, active));
    }
  }

  if (!editorInteraction.draggingGizmo &&
      ImGui::IsMouseClicked(ImGuiMouseButton_Left) &&
      hovered != GizmoAxis::None) {
    editorInteraction.activeAxis = hovered;

    editorInteraction.draggingGizmo = true;
  }

  if (editorInteraction.draggingGizmo &&
      !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
    editorInteraction.draggingGizmo = false;

    editorInteraction.activeAxis = GizmoAxis::None;

    return;
  }

  if (!editorInteraction.draggingGizmo ||
      editorInteraction.activeAxis == GizmoAxis::None) {
    return;
  }

  const int activeIndex = static_cast<int>(editorInteraction.activeAxis);

  const ProjectedPoint &activeEndpoint =
      endpoints[static_cast<std::size_t>(activeIndex)];

  const float screenX = activeEndpoint.screen.x - origin.screen.x;

  const float screenY = activeEndpoint.screen.y - origin.screen.y;

  const float screenLength = std::sqrt(screenX * screenX + screenY * screenY);

  if (screenLength <= 0.001f) {
    return;
  }

  const float normalizedX = screenX / screenLength;

  const float normalizedY = screenY / screenLength;

  const ImVec2 delta = ImGui::GetIO().MouseDelta;

  const float pixels = delta.x * normalizedX + delta.y * normalizedY;

  if (scaleMode) {
    const float scaleDelta = pixels * 0.01f;

    switch (editorInteraction.activeAxis) {
    case GizmoAxis::X:
      state.modelTransform.scale.x =
          std::max(0.01f, state.modelTransform.scale.x + scaleDelta);
      break;

    case GizmoAxis::Y:
      state.modelTransform.scale.y =
          std::max(0.01f, state.modelTransform.scale.y + scaleDelta);
      break;

    case GizmoAxis::Z:
      state.modelTransform.scale.z =
          std::max(0.01f, state.modelTransform.scale.z + scaleDelta);
      break;

    case GizmoAxis::None:
      break;
    }

    return;
  }

  const eld::math::Vec3 direction =
      axisDirection(state.modelTransform, editorInteraction.activeAxis);

  state.modelTransform.position =
      state.modelTransform.position +
      direction * (pixels * worldUnitsPerPixel(state, origin.depth));
}

std::vector<ImVec2> projectedRing(CacheExplorerState &state,
                                  const ImVec2 &viewportPosition,
                                  GizmoAxis axis, float radius) {
  std::vector<ImVec2> result;

  constexpr int Segments = 64;

  result.reserve(Segments + 1);

  const eld::math::Mat4 rotation = rotationMatrix(state.modelTransform);

  for (int index = 0; index <= Segments; ++index) {
    const float angle = static_cast<float>(index) /
                        static_cast<float>(Segments) * 6.28318530718f;

    eld::math::Vec3 local;

    switch (axis) {
    case GizmoAxis::X:
      local = {0.0f, std::cos(angle) * radius, std::sin(angle) * radius};
      break;

    case GizmoAxis::Y:
      local = {std::cos(angle) * radius, 0.0f, std::sin(angle) * radius};
      break;

    case GizmoAxis::Z:
      local = {std::cos(angle) * radius, std::sin(angle) * radius, 0.0f};
      break;

    case GizmoAxis::None:
      break;
    }

    const eld::math::Vec4 rotated =
        rotation.transform({local.x, local.y, local.z, 0.0f});

    const ProjectedPoint point =
        projectWorld(state, viewportPosition,
                     state.modelTransform.position +
                         eld::math::Vec3{rotated.x, rotated.y, rotated.z});

    if (point.valid) {
      result.push_back(point.screen);
    }
  }

  return result;
}

float distanceToPolyline(const ImVec2 &point, const std::vector<ImVec2> &line) {
  if (line.size() < 2) {
    return 100000.0f;
  }

  float best = 100000.0f;

  for (std::size_t index = 1; index < line.size(); ++index) {
    best =
        std::min(best, distanceToSegment(point, line[index - 1], line[index]));
  }

  return best;
}

void drawRotateGizmo(CacheExplorerState &state, const ImVec2 &viewportPosition,
                     ImDrawList *drawList) {
  const ProjectedPoint origin =
      projectWorld(state, viewportPosition, state.modelTransform.position);

  if (!origin.valid) {
    return;
  }

  const float radius = worldUnitsPerPixel(state, origin.depth) * 68.0f;

  std::array<std::vector<ImVec2>, 3> rings;

  for (int axisIndex = 0; axisIndex < 3; ++axisIndex) {
    rings[static_cast<std::size_t>(axisIndex)] = projectedRing(
        state, viewportPosition, static_cast<GizmoAxis>(axisIndex), radius);
  }

  const ImVec2 mouse = ImGui::GetIO().MousePos;

  GizmoAxis hovered = GizmoAxis::None;

  float closestDistance = 9.0f;

  for (int axisIndex = 0; axisIndex < 3; ++axisIndex) {
    const float distance =
        distanceToPolyline(mouse, rings[static_cast<std::size_t>(axisIndex)]);

    if (distance < closestDistance) {
      closestDistance = distance;

      hovered = static_cast<GizmoAxis>(axisIndex);
    }
  }

  for (int axisIndex = 0; axisIndex < 3; ++axisIndex) {
    const GizmoAxis axis = static_cast<GizmoAxis>(axisIndex);

    const bool active = editorInteraction.activeAxis == axis ||
                        (!editorInteraction.draggingGizmo && hovered == axis);

    const std::vector<ImVec2> &ring =
        rings[static_cast<std::size_t>(axisIndex)];

    for (std::size_t index = 1; index < ring.size(); ++index) {
      drawList->AddLine(ring[index - 1], ring[index], axisColor(axis, active),
                        active ? 4.0f : 2.5f);
    }
  }

  if (!editorInteraction.draggingGizmo &&
      ImGui::IsMouseClicked(ImGuiMouseButton_Left) &&
      hovered != GizmoAxis::None) {
    editorInteraction.activeAxis = hovered;

    editorInteraction.draggingGizmo = true;
  }

  if (editorInteraction.draggingGizmo &&
      !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
    editorInteraction.draggingGizmo = false;

    editorInteraction.activeAxis = GizmoAxis::None;

    return;
  }

  if (!editorInteraction.draggingGizmo ||
      editorInteraction.activeAxis == GizmoAxis::None) {
    return;
  }

  const ImVec2 delta = ImGui::GetIO().MouseDelta;

  const float angleDelta = (delta.x - delta.y) * 0.012f;

  switch (editorInteraction.activeAxis) {
  case GizmoAxis::X:
    state.modelTransform.rotation.x += angleDelta;
    break;

  case GizmoAxis::Y:
    state.modelTransform.rotation.y += angleDelta;
    break;

  case GizmoAxis::Z:
    state.modelTransform.rotation.z += angleDelta;
    break;

  case GizmoAxis::None:
    break;
  }
}

eld::math::Vec3 editorCameraForward(const CacheExplorerState &state) {
  const float pitch = state.camera.rotation.x;

  const float yaw = state.camera.rotation.y;

  return {std::cos(pitch) * std::sin(yaw), -std::sin(pitch),
          std::cos(pitch) * std::cos(yaw)};
}

eld::math::Vec3 editorCameraRight(const CacheExplorerState &state) {
  const float yaw = state.camera.rotation.y;

  return {std::cos(yaw), 0.0f, -std::sin(yaw)};
}

eld::math::Vec3 editorCameraUp(const CacheExplorerState &state) {
  return editorCameraForward(state)
      .cross(editorCameraRight(state))
      .normalized();
}

void updateEditorCameraPosition(CacheExplorerState &state) {
  state.camera.position =
      state.viewportCameraPivot -
      editorCameraForward(state) * state.viewportCameraDistance;
}

void resetEditorCamera(CacheExplorerState &state) {
  viewer::resetCamera(state);
}

void updateEditorNavigation(CacheExplorerState &state,
                            const ImVec2 &viewportPosition,
                            const ImVec2 &viewportSize) {
  if (!state.activeRenderModel) {
    return;
  }

  ImGuiIO &io = ImGui::GetIO();

  if (!mouseInside(io.MousePos, viewportPosition, viewportSize)) {
    return;
  }

  if (io.WantTextInput || editorInteraction.draggingGizmo) {
    return;
  }

  if ((state.readOnlyViewer || state.selection.key.starts_with("forge/shared-model/")) &&
      (!ImGui::IsWindowHovered() ||
       ImGui::IsAnyItemActive())) {
    return;
  }


  if (state.readOnlyViewer &&
      ImGui::IsWindowHovered() &&
      !ImGui::IsAnyItemActive()) {

    if (ImGui::IsKeyPressed(ImGuiKey_Home,false)) {
      state.viewerAutoOrbit = false;
      resetEditorCamera(state);
    }

    if (ImGui::IsMouseDown(ImGuiMouseButton_Right)) {
      const float forward =
          float(ImGui::IsKeyDown(ImGuiKey_W)) -
          float(ImGui::IsKeyDown(ImGuiKey_S));

      const float sideways =
          float(ImGui::IsKeyDown(ImGuiKey_D)) -
          float(ImGui::IsKeyDown(ImGuiKey_A));

      const float vertical =
          float(ImGui::IsKeyDown(ImGuiKey_E)) -
          float(ImGui::IsKeyDown(ImGuiKey_Q));

      if (forward != 0.f || sideways != 0.f ||
          vertical != 0.f) {

        state.viewerAutoOrbit = false;

        // Free look while translating.
        state.camera.rotation.y += io.MouseDelta.x * .01f;

        state.camera.rotation.x = std::clamp(
            state.camera.rotation.x + io.MouseDelta.y * .01f,
            -1.45f,1.45f);

        const auto direction =
            editorCameraForward(state) * forward +
            editorCameraRight(state) * sideways +
            eld::math::Vec3{0.f,vertical,0.f};

        const float speed = std::clamp(
            state.viewportCameraDistance * .65f,
            25.f,2500.f) * (io.KeyShift ? 3.f : 1.f);

        state.camera.position =
            state.camera.position +
            direction.normalized() * speed *
                std::min(io.DeltaTime,.05f);

        // Preserve camera position when returning to orbit.
        state.viewportCameraPivot =
            state.camera.position +
            editorCameraForward(state) *
                state.viewportCameraDistance;

        return;
      }
    }
  }

  // RMB = orbit the VIEW, not the selected model.
  if (ImGui::IsMouseDragging(ImGuiMouseButton_Right, 1.0f)) {
    state.camera.rotation.y += io.MouseDelta.x * 0.01f;

    state.camera.rotation.x += io.MouseDelta.y * 0.01f;

    state.camera.rotation.x =
        std::clamp(state.camera.rotation.x, -1.45f, 1.45f);

    updateEditorCameraPosition(state);
  }

  // MMB = pan the editor view in camera-local X/Y while preserving orbit.
  if (ImGui::IsMouseDragging(ImGuiMouseButton_Middle, 1.0f)) {
    const ProjectedPoint pivot =
        projectWorld(state, viewportPosition, state.viewportCameraPivot);

    const float unitsPerPixel =
        pivot.valid ? worldUnitsPerPixel(state, pivot.depth)
                    : std::max(state.viewportCameraDistance / 600.0f, 0.1f);

    const eld::math::Vec3 right = editorCameraRight(state);

    const eld::math::Vec3 up = editorCameraUp(state);

    const eld::math::Vec3 pan = right * (-io.MouseDelta.x * unitsPerPixel) +
                                up * (io.MouseDelta.y * unitsPerPixel);

    state.viewportCameraPivot = state.viewportCameraPivot + pan;

    state.camera.position = state.camera.position + pan;
  }

  // Wheel = dolly camera toward/away from the orbit pivot.
  if (std::abs(io.MouseWheel) > 0.001f) {
    state.viewportCameraDistance *= std::pow(0.88f, io.MouseWheel);

    state.viewportCameraDistance =
        std::clamp(state.viewportCameraDistance, 25.0f, 5000.0f);

    updateEditorCameraPosition(state);
  }

  // F = focus the orbit pivot on the selected model without moving it.
  if (ImGui::IsKeyPressed(ImGuiKey_F) &&
      !state.selection.key.starts_with("forge/shared-model/")) {
    if (state.readOnlyViewer) {
      viewer::focusAsset(state);
    } else {
      state.viewportCameraPivot =
          state.modelTransform.position;

      updateEditorCameraPosition(state);
    }
  }
}

void renderViewportToolbar(CacheExplorerState &state, const ImVec2 &) {
  ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 4.0f);

  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(4.0f, 4.0f));

  const auto modeButton = [&state](const char *label, ViewportGizmoMode mode) {
    const bool active = state.viewportGizmoMode == mode;

    if (active) {
      ImGui::PushStyleColor(ImGuiCol_Button,
                            ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
    }

    if (ImGui::SmallButton(label)) {
      state.viewportGizmoMode = mode;
    }

    if (active) {
      ImGui::PopStyleColor();
    }
  };

  modeButton("Move [W]", ViewportGizmoMode::Move);

  ImGui::SameLine();

  modeButton("Rotate [E]", ViewportGizmoMode::Rotate);

  ImGui::SameLine();

  modeButton("Scale [R]", ViewportGizmoMode::Scale);

  ImGui::SameLine();

  if (ImGui::SmallButton(state.showEditorGrid ? "Grid: On" : "Grid: Off")) {
    state.showEditorGrid = !state.showEditorGrid;
  }

  ImGui::SameLine();

  if (ImGui::SmallButton("Reset Model")) {
    state.modelTransform = {};
  }

  ImGui::SameLine();

  if (ImGui::SmallButton("Focus [F]")) {
    state.viewportCameraPivot = state.modelTransform.position;

    updateEditorCameraPosition(state);
  }

  ImGui::SameLine();

  if (ImGui::SmallButton("Reset View")) {
    resetEditorCamera(state);
  }

  ImGui::PopStyleVar(2);
}

// Shared transform gesture: mesh editing or native NPC appearance scaling.
void highlightModelPick(const CacheExplorerState& state, ImVec2 origin, ImVec2 size,
                        const forge::ProjectedModelFace& face, forge::ElementKind kind,
                        forge::GeometryId id) {
  const auto point = [&](auto vertex) {
    const auto& p = face.vertices.at(vertex);
    return ImVec2{origin.x+p.x, origin.y+p.y};
  };
  const auto& rgb = state.viewerHighlightColor;
  const auto outline = ImGui::GetColorU32(ImVec4(rgb[0],rgb[1],rgb[2],1.f));
  const auto fill = ImGui::GetColorU32(ImVec4(rgb[0],rgb[1],rgb[2],state.viewerHighlightOpacity));
  auto* draw = ImGui::GetWindowDrawList();
  draw->PushClipRect(origin,{origin.x+size.x,origin.y+size.y},true);
  if (kind == forge::ElementKind::Vertex) {
    draw->AddCircleFilled(point(id),5.f,outline);
    draw->AddCircle(point(id),7.f,IM_COL32(15,20,25,230),0,1.5f);
  } else if (kind == forge::ElementKind::Edge) {
    const auto [a,b] = face.edges.at(id);
    draw->AddLine(point(a),point(b),outline,3.f);
  } else {
    for (const auto& [a,b,c] : face.triangles)
      draw->AddTriangleFilled(point(a),point(b),point(c),fill);
    for (const auto& [edge,ends] : face.edges)
      draw->AddLine(point(ends.first),point(ends.second),outline,1.8f);
  }
  draw->PopClipRect();
}

void inspectModelPick(CacheExplorerState& state, ImVec2 origin, ImVec2 size, bool glPreview) {
  const auto& io = ImGui::GetIO();
  const bool click = ImGui::IsMouseClicked(ImGuiMouseButton_Left);
  if (!click && !state.viewerHighlightEnabled) return;
  const float x = std::floor(io.MousePos.x-origin.x) + .5f;
  const float y = std::floor(io.MousePos.y-origin.y) + .5f;
  render::RenderScene scene;
  scene.camera = state.camera;
  scene.camera.viewportWidth = state.viewportWidth;
  scene.camera.viewportHeight = state.viewportHeight;
  scene.objects.push_back({.model=state.activeRenderModel,.transform=state.modelTransform,.pose=state.activePose});
  const auto hit = render::ScenePicker{}.pick(scene,x,y,glPreview ?
      render::PickingProjection::OpenGLPreview : render::PickingProjection::SoftwarePreview);
  const auto face = hit ? forge::projectModelFace(scene,*hit) : std::nullopt;
  const auto kind = state.studioElementMode ?
      static_cast<forge::ElementKind>(state.studioElementKind) : forge::ElementKind::Face;
  const auto picked = face ? face->pick(kind,x,y) : std::nullopt;
  if (picked && state.viewerHighlightEnabled) {
    highlightModelPick(state,origin,size,*face,kind,*picked);
    ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    if (!state.studioElementMode) ImGui::SetTooltip("Mesh #%u",unsigned(face->mesh));
    else {
      const auto* label = kind == forge::ElementKind::Face ? "Face" :
                          kind == forge::ElementKind::Edge ? "Edge" : "Vertex";
      ImGui::SetTooltip("%s #%u · Mesh #%u", label,unsigned(*picked),unsigned(face->mesh));
    }
  }
  // Hover feedback never mutates selection, document state or the undo history.
  if (!click) return;
  auto& elements = state.studioElements;
  if (!face || face->mesh != state.studioSelectedMesh || (!io.KeyShift && !io.KeyCtrl))
    elements.clear();
  state.studioSelectedMesh = face ? std::optional{face->mesh} : std::nullopt;
  if (picked && state.studioElementMode) {
    const auto it = std::find(elements.begin(),elements.end(),*picked);
    if (it == elements.end()) elements.push_back(*picked);
    else elements.erase(it);
  }
  state.studioElementRevision = state.studioModelRevision;
}

bool sharedMoveGizmo(CacheExplorerState& state, const ImVec2& pos, const ImVec2& size, bool& overHandle) {
  using Drag = CacheExplorerState::SharedTransformDrag;
  auto& drag = state.sharedTransformDrag;
  state.studioDragPreview.reset();
  state.npcScalePreview.reset();
  const bool npc = state.readOnlyViewer && state.npcScaleTool &&
      state.npcScaleTarget && state.npcScaleTarget->key == state.selection.key;
  const bool mesh = !state.readOnlyViewer && state.studioMoveAllowed &&
      state.studioSelectedMesh && state.selection.key.starts_with("forge/shared-model/");
  const auto mode = npc ? ViewportGizmoMode::Scale : state.viewportGizmoMode;
  const auto mouse = ImGui::GetIO().MousePos;
  if (drag && (state.selection.key != drag->move.key ||
      (drag->npc ? (!npc || state.npcScaleTarget != drag->npc) :
          (!mesh || state.studioSelectedMesh != drag->move.mesh ||
           state.studioModelRevision != drag->move.revision)) ||
      mode != drag->move.mode || ImGui::IsKeyPressed(ImGuiKey_Escape) ||
      ImGui::IsMouseDown(ImGuiMouseButton_Right))) {
    drag.reset();
    return true;
  }
  if ((!npc && !mesh) || !state.activeRenderModel) { drag.reset(); return false; }
  const auto* bounds = static_cast<const eld::render::ModelBounds*>(nullptr);
  if (npc) {
    if (state.activeRenderModel->bounds) bounds = &*state.activeRenderModel->bounds;
  } else {
    for (const auto& renderMesh : state.activeRenderModel->meshes)
      if (renderMesh.sourceMeshId == state.studioSelectedMesh && renderMesh.bounds) {
        bounds = &*renderMesh.bounds;
        break;
      }
  }
  if (!bounds) { drag.reset(); return false; }
  auto center = (bounds->minimum + bounds->maximum)*.5f;

  std::vector<std::uint32_t> vertices;
  if (!npc && state.studioElementMode) {
    const auto selected = [&](std::uint32_t id) {
      return std::find(state.studioElements.begin(),state.studioElements.end(),id)!=state.studioElements.end();
    };
    std::map<std::uint32_t,eld::math::Vec3> points;
    for (const auto& mesh:state.activeRenderModel->meshes) {
      if (mesh.sourceMeshId!=state.studioSelectedMesh || mesh.sourceVertexIds.size()!=mesh.vertices.size()) continue;
      const auto add=[&](std::size_t i) {
        if (i<mesh.vertices.size()) points.emplace(mesh.sourceVertexIds[i],mesh.vertices[i].position);
      };
      if (state.studioElementKind==0) {
        for (std::size_t i=0;i<mesh.vertices.size();++i) if (selected(mesh.sourceVertexIds[i])) add(i);
      } else if (state.studioElementKind==1) {
        for (const auto& edge:mesh.sourceEdges) if (selected(edge.id))
          for (std::size_t i=0;i<mesh.vertices.size();++i)
            if (mesh.sourceVertexIds[i]==edge.a || mesh.sourceVertexIds[i]==edge.b) add(i);
      } else {
        for (std::size_t i=0;i<mesh.sourceFaceIds.size() && i*3+2<mesh.indices.size();++i)
          if (selected(mesh.sourceFaceIds[i])) for (int j=0;j<3;++j) add(mesh.indices[i*3+j]);
      }
    }
    if (points.empty()) { drag.reset(); return false; }
    center={};
    for (const auto& [id,p]:points) { vertices.push_back(id); center=center+p; }
    center=center*(1.f/static_cast<float>(points.size()));
  }
  const auto nativeCenter = center;
  const auto matrix = eld::render::buildModelMatrix(state.modelTransform);
  center = matrix.transformPoint(nativeCenter);
  const auto nativeToWorld = [&](eld::math::Vec3 axis) {
    return matrix.transformPoint(nativeCenter+axis)-center;
  };
  if (drag && drag->move.vertices!=vertices) { drag.reset(); return true; }
  auto* draw = ImGui::GetWindowDrawList();
  const auto radial = [&](const Drag& gesture) -> std::optional<eld::math::Vec3> {
    auto camera = state.camera;
    camera.viewportWidth = static_cast<std::uint32_t>(std::max(state.viewportWidth,1));
    camera.viewportHeight = static_cast<std::uint32_t>(std::max(state.viewportHeight,1));
    const auto ray = eld::render::makePreviewSceneRay(camera,mouse.x-pos.x,mouse.y-pos.y);
    if (!ray) return std::nullopt;
    const float denominator = ray->direction.dot(gesture.worldAxis);
    if (std::abs(denominator) < .001f) return std::nullopt;
    const float t = (gesture.center-ray->origin).dot(gesture.worldAxis)/denominator;
    if (!std::isfinite(t) || t <= 0) return std::nullopt;
    const auto v = ray->origin + ray->direction*t - gesture.center;
    if (!std::isfinite(v.length()) || v.length() < .001f) return std::nullopt;
    return v.normalized();
  };
  if (drag) {
    const float pixels = (mouse.x-drag->mouse.x)*drag->direction.x + (mouse.y-drag->mouse.y)*drag->direction.y;
    const float factor = transformGesture::scaleFactor(pixels,ImGui::GetIO().KeyCtrl);
    if (drag->move.mode == ViewportGizmoMode::Rotate) {
      if (const auto current = radial(*drag)) {
        if (drag->previousRadial) {
          const auto& previous = *drag->previousRadial;
          drag->angle += std::atan2(drag->worldAxis.dot(previous.cross(*current)),
                                    previous.dot(*current))*57.2957795131f;
        }
        drag->previousRadial = current;
      } else {
        drag->previousRadial.reset();
      }
      const float degrees = transformGesture::rotation(drag->angle,ImGui::GetIO().KeyCtrl);
      drag->move.offset = drag->axis * degrees;
    }
    else if (drag->move.mode == ViewportGizmoMode::Scale)
      drag->move.offset = drag->uniform ? eld::math::Vec3{factor,factor,factor} : eld::math::Vec3{1,1,1} + drag->axis*(factor-1.f);
    else {
      const float distance = transformGesture::translation(pixels,drag->unitsPerPixel,ImGui::GetIO().KeyCtrl);
      drag->move.offset = drag->axis * distance;
    }
    // Preview only: never modify the authoritative model or its revision.
    const auto& move = drag->move;
    if (drag->npc) {
      auto appearance = *drag->npc;
      if (drag->uniform) {
        appearance.values = scaleNpcAppearance(appearance.values,false,factor);
        appearance.values = scaleNpcAppearance(appearance.values,true,factor);
      } else appearance.values = scaleNpcAppearance(appearance.values, drag->axis.y != 0.f, factor);
      state.npcScalePreview = appearance;
    } else {
      auto model = *state.activeRenderModel;
      const auto offset = move.offset;
      constexpr float radians = 0.017453292519943295f;
      auto basis = eld::math::Mat4::identity();
      auto normals = basis;
      if (move.mode == ViewportGizmoMode::Rotate) {
        basis = eld::math::Mat4::rotationX(offset.x*radians) *
                eld::math::Mat4::rotationY(offset.y*radians) *
                eld::math::Mat4::rotationZ(offset.z*radians);
        normals = basis;
      } else if (move.mode == ViewportGizmoMode::Scale) {
        basis = eld::math::Mat4::scale(offset);
        normals = eld::math::Mat4::scale({1/offset.x,1/offset.y,1/offset.z});
      }
      for (auto& mesh : model.meshes) {
        if (mesh.sourceMeshId != move.mesh) continue;
        for (std::size_t i=0;i<mesh.vertices.size();++i) {
          auto& vertex=mesh.vertices[i];
          if (!move.vertices.empty() && (i>=mesh.sourceVertexIds.size() ||
              std::find(move.vertices.begin(),move.vertices.end(),mesh.sourceVertexIds[i])==move.vertices.end())) continue;
          if (move.mode == ViewportGizmoMode::Move)
            vertex.position = vertex.position + offset;
          else {
            vertex.position = basis.transformPoint(vertex.position-move.pivot)+move.pivot;
            vertex.normal = normals.transformPoint(vertex.normal).normalized();
          }
        }
      }
      state.studioDragPreview = eld::render::RenderModel::create(std::move(model));
    }
    // Keep the active handle in its axis color, without displacement guides.
    const auto color = drag->uniform ? IM_COL32(245,220,130,255) :
        axisColor(static_cast<GizmoAxis>(drag->axis.x != 0 ? 0 : drag->axis.y != 0 ? 1 : 2),true);
    const auto pivot = move.mode == ViewportGizmoMode::Move
        ? matrix.transformPoint(move.pivot + move.offset) : drag->center;
    const float radius = std::max(1.f,state.viewportCameraDistance*.18f);
    if (move.mode == ViewportGizmoMode::Rotate) {
      const auto u = nativeToWorld(drag->axis.x != 0 ? eld::math::Vec3{0,1,0} : eld::math::Vec3{1,0,0}).normalized();
      const auto w = drag->worldAxis.cross(u);
      for (int j=0;j<64;++j) {
        const float a=float(j)*6.28318530718f/64.f;
        const float b=float(j+1)*6.28318530718f/64.f;
        const auto q=projectWorld(state,pos,pivot+(u*std::cos(a)+w*std::sin(a))*radius);
        const auto r=projectWorld(state,pos,pivot+(u*std::cos(b)+w*std::sin(b))*radius);
        if (q.valid && r.valid) draw->AddLine(q.screen,r.screen,color,3.f);
      }
    } else if (drag->uniform) {
      const auto q=projectWorld(state,pos,pivot);
      if (q.valid) draw->AddRectFilled({q.screen.x-7,q.screen.y-7},{q.screen.x+7,q.screen.y+7},color,2.f);
    } else {
      const auto q=projectWorld(state,pos,pivot);
      const auto r=projectWorld(state,pos,pivot+drag->worldAxis*radius);
      if (q.valid && r.valid) {
        draw->AddLine(q.screen,r.screen,color,3.f);
        if (move.mode == ViewportGizmoMode::Scale)
          draw->AddRectFilled({r.screen.x-5,r.screen.y-5},{r.screen.x+5,r.screen.y+5},color);
      }
    }
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
      if (ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
        if (drag->npc) {
          if (state.npcScalePreview && state.npcScalePreview->values != drag->npc->values)
            state.npcPendingScale = state.npcScalePreview;
        } else if (move.mode == ViewportGizmoMode::Rotate ? move.offset.length() > .01f :
                   move.mode == ViewportGizmoMode::Scale ? (move.offset-eld::math::Vec3{1,1,1}).length() > .001f :
                   move.offset.length() > .001f) {
          state.studioPendingMove = drag->move;
        }
      }
      drag.reset();
      state.studioDragPreview.reset();
      state.npcScalePreview.reset();
    }
    return true;
  }
  const auto origin = projectWorld(state,pos,center);
  if (!origin.valid) return false;
  const float length = std::max(1.f,state.viewportCameraDistance*.18f);
  float best = 9.f;
  std::optional<Drag> candidate;
  for (int i=0;i<3;++i) {
    const eld::math::Vec3 axis{float(i==0),float(i==1),float(i==2)};
    const auto worldVector = nativeToWorld(axis);
    const float worldUnitsPerNative = worldVector.length();
    if (!std::isfinite(worldUnitsPerNative) || worldUnitsPerNative < .0001f) continue;
    const auto worldAxis = worldVector * (1.f/worldUnitsPerNative);
    const auto end = projectWorld(state,pos,center+worldAxis*length);
    if (!end.valid) continue;
    const float dx=end.screen.x-origin.screen.x, dy=end.screen.y-origin.screen.y;
    const float pixels=std::sqrt(dx*dx+dy*dy);
    if (pixels<12.f && mode != ViewportGizmoMode::Rotate) continue;
    const auto color=axisColor(static_cast<GizmoAxis>(i),false);
    float distance = 10000.f;
    ImVec2 direction{dx/std::max(pixels,.01f),dy/std::max(pixels,.01f)};
    if (mode == ViewportGizmoMode::Rotate) {
      const auto u = nativeToWorld({float(i==2),float(i==0),float(i==1)}).normalized();
      const auto w = worldAxis.cross(u);
      for (int j=0;j<64;++j) {
        const float a=float(j)*6.28318530718f/64.f;
        const float b=float(j+1)*6.28318530718f/64.f;
        const auto q=projectWorld(state,pos,center+(u*std::cos(a)+w*std::sin(a))*length);
        const auto r=projectWorld(state,pos,center+(u*std::cos(b)+w*std::sin(b))*length);
        if (!q.valid || !r.valid) continue;
        draw->AddLine(q.screen,r.screen,color,2.f);
        const float d=distanceToSegment(mouse,q.screen,r.screen);
        const float tx=r.screen.x-q.screen.x,ty=r.screen.y-q.screen.y;
        const float n=std::sqrt(tx*tx+ty*ty);
        if (d<distance && n>.1f) { distance=d; direction={tx/n,ty/n}; }
      }
    } else {
      draw->AddLine(origin.screen,end.screen,color,3);
      if (mode == ViewportGizmoMode::Scale)
        draw->AddRectFilled({end.screen.x-5,end.screen.y-5},{end.screen.x+5,end.screen.y+5},color);
      else
        draw->AddTriangleFilled(end.screen,{end.screen.x-direction.x*13-direction.y*5,end.screen.y-direction.y*13+direction.x*5},{end.screen.x-direction.x*13+direction.y*5,end.screen.y-direction.y*13-direction.x*5},color);
      distance=distanceToSegment(mouse,origin.screen,end.screen);
    }
    if (distance<best) {
      best=distance;
      candidate=Drag{{state.selection.key,state.studioSelectedMesh.value_or(0),
          npc ? state.npcScaleTarget->revision : state.studioModelRevision,{},mode,nativeCenter},
          {mouse.x,mouse.y},{direction.x,direction.y},axis,worldAxis,center,length/(std::max(pixels,.01f)*worldUnitsPerNative)};
      if (npc) candidate->npc = state.npcScaleTarget;
    }
  }
  if (mode == ViewportGizmoMode::Scale) {
    const bool hovered = std::abs(mouse.x-origin.screen.x) <= 8.f && std::abs(mouse.y-origin.screen.y) <= 8.f;
    const auto color = hovered ? IM_COL32(255,240,190,255) : IM_COL32(220,200,140,255);
    draw->AddRectFilled({origin.screen.x-6,origin.screen.y-6},{origin.screen.x+6,origin.screen.y+6},color,2.f);
    if (hovered) {
      candidate = Drag{{state.selection.key,state.studioSelectedMesh.value_or(0),
          npc ? state.npcScaleTarget->revision : state.studioModelRevision,{},mode,nativeCenter},
          {mouse.x,mouse.y},{0,-1},{},{},center,0.f};
      candidate->uniform = true;
      if (npc) candidate->npc = state.npcScaleTarget;
    }
  }
  if (candidate && mouseInside(mouse,pos,size) && ImGui::IsWindowHovered() &&
      !ImGui::IsAnyItemActive()) {
    overHandle = true;
    const auto tint = IM_COL32(255,235,170,255);
    if (!candidate->uniform && mode != ViewportGizmoMode::Rotate) {
      const auto handle = projectWorld(state,pos,center+candidate->worldAxis*length);
      if (handle.valid) draw->AddCircle(handle.screen,8.f,tint,0,2.f);
    }
    const char* axisName = candidate->axis.x != 0 ? "X" : candidate->axis.y != 0 ? "Y" : "Z";
    if (candidate->uniform) ImGui::SetTooltip("Uniform scale · drag up/down · Ctrl snap");
    else if (npc) ImGui::SetTooltip("%s · Ctrl snap",candidate->axis.y != 0.f ? "Scale Y (height)" : "Scale X / Z (width and depth)");
    else ImGui::SetTooltip("%s %s (native axis) · Ctrl snap",
        mode == ViewportGizmoMode::Move ? "Move" : mode == ViewportGizmoMode::Rotate ? "Rotate" : "Scale",axisName);
  }
  if (candidate && (!npc || state.npcScaleCanStart) &&
      mouseInside(mouse,pos,size) && ImGui::IsWindowHovered() &&
      !ImGui::IsAnyItemActive() && !ImGui::IsMouseDown(ImGuiMouseButton_Right) &&
      ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
    if (candidate->move.mode == ViewportGizmoMode::Rotate) {
      candidate->previousRadial = radial(*candidate);
      if (!candidate->previousRadial) return true;
    }
    candidate->move.vertices=vertices;
    drag=candidate;
    if (npc) state.viewerAutoOrbit = false;
    return true;
  }
  return false;
}

void renderEditorOverlay(CacheExplorerState &state,
                         const ImVec2 &viewportPosition,
                         const ImVec2 &viewportSize) {
  if (!state.activeRenderModel) {
    return;
  }

  ImGuiIO &io = ImGui::GetIO();

  if (state.readOnlyViewer) {
    editorInteraction = {};
    updateEditorNavigation(state, viewportPosition, viewportSize);
    if (state.viewerAutoOrbit && !state.npcComponentRequest &&
        !(state.activeNpc && ImGui::IsPopupOpen("",ImGuiPopupFlags_AnyPopup)) &&
        !ImGui::IsMouseDown(ImGuiMouseButton_Right) &&
        !ImGui::IsMouseDown(ImGuiMouseButton_Middle)) {
      state.camera.rotation.y = std::remainder(
          state.camera.rotation.y + 0.35f * io.DeltaTime,
          6.28318530718f);
      updateEditorCameraPosition(state);
    }
    return;
  }

  if (!io.WantTextInput) {
    if (ImGui::IsKeyPressed(ImGuiKey_W)) {
      state.viewportGizmoMode = ViewportGizmoMode::Move;
    }

    if (ImGui::IsKeyPressed(ImGuiKey_E)) {
      state.viewportGizmoMode = ViewportGizmoMode::Rotate;
    }

    if (ImGui::IsKeyPressed(ImGuiKey_R)) {
      state.viewportGizmoMode = ViewportGizmoMode::Scale;
    }
  }

  updateEditorNavigation(state, viewportPosition, viewportSize);

  ImDrawList *drawList = ImGui::GetWindowDrawList();

  drawEditorGrid(state, viewportPosition, drawList);

  if (state.showViewportGizmo) {
    switch (state.viewportGizmoMode) {
    case ViewportGizmoMode::Move:
      drawLinearGizmo(state, viewportPosition, drawList, false);
      break;

    case ViewportGizmoMode::Rotate:
      drawRotateGizmo(state, viewportPosition, drawList);
      break;

    case ViewportGizmoMode::Scale:
      drawLinearGizmo(state, viewportPosition, drawList, true);
      break;
    }
  }
}

void setAxisDrawColor(SDL_Renderer *renderer, GizmoAxis axis, bool active) {
  if (active) {
    SDL_SetRenderDrawColor(renderer, 255, 220, 80, 255);
    return;
  }

  switch (axis) {
  case GizmoAxis::X:
    SDL_SetRenderDrawColor(renderer, 235, 80, 80, 255);
    break;

  case GizmoAxis::Y:
    SDL_SetRenderDrawColor(renderer, 90, 220, 100, 255);
    break;

  case GizmoAxis::Z:
    SDL_SetRenderDrawColor(renderer, 80, 150, 245, 255);
    break;

  case GizmoAxis::None:
    SDL_SetRenderDrawColor(renderer, 255, 255, 255, 255);
    break;
  }
}

void drawEditorGridSdl(SDL_Renderer *renderer, CacheExplorerState &state,
                       const ImVec2 &viewportPosition) {
  if (renderer == nullptr || !state.showEditorGrid ||
      !state.activeRenderModel) {
    return;
  }

  // The editor grid is world space, not part of the selected model.
  // Moving/rotating/scaling the model must not drag the floor with it.
  const eld::math::Mat4 model = eld::math::Mat4::identity();

  constexpr int HalfLines = 10;
  constexpr float Spacing = 50.0f;
  constexpr float Extent = HalfLines * Spacing;

  for (int line = -HalfLines; line <= HalfLines; ++line) {
    const float offset = static_cast<float>(line) * Spacing;

    const eld::math::Vec3 xStart =
        model.transformPoint({-Extent, 0.0f, offset});

    const eld::math::Vec3 xEnd = model.transformPoint({Extent, 0.0f, offset});

    const eld::math::Vec3 zStart =
        model.transformPoint({offset, 0.0f, -Extent});

    const eld::math::Vec3 zEnd = model.transformPoint({offset, 0.0f, Extent});

    const ProjectedPoint px0 = projectWorld(state, viewportPosition, xStart);

    const ProjectedPoint px1 = projectWorld(state, viewportPosition, xEnd);

    const ProjectedPoint pz0 = projectWorld(state, viewportPosition, zStart);

    const ProjectedPoint pz1 = projectWorld(state, viewportPosition, zEnd);

    const auto &gridColor =
        line == 0 ? ui::themePalette().gridMajor : ui::themePalette().gridMinor;

    SDL_SetRenderDrawColor(renderer, gridColor[0], gridColor[1], gridColor[2],
                           gridColor[3]);

    if (px0.valid && px1.valid) {
      SDL_RenderLine(renderer, px0.screen.x, px0.screen.y, px1.screen.x,
                     px1.screen.y);
    }

    if (pz0.valid && pz1.valid) {
      SDL_RenderLine(renderer, pz0.screen.x, pz0.screen.y, pz1.screen.x,
                     pz1.screen.y);
    }
  }
}

void drawLinearGizmoSdl(SDL_Renderer *renderer, CacheExplorerState &state,
                        const ImVec2 &viewportPosition, bool scaleMode) {
  if (renderer == nullptr || !state.showViewportGizmo) {
    return;
  }

  const ProjectedPoint originProbe =
      projectWorld(state, viewportPosition, state.modelTransform.position);

  if (!originProbe.valid) {
    return;
  }

  const float axisLengthWorld =
      worldUnitsPerPixel(state, originProbe.depth) * 78.0f;

  std::array<ProjectedPoint, 3> endpoints;

  ProjectedPoint origin;

  const ImVec2 mouse = ImGui::GetIO().MousePos;

  const GizmoAxis hovered = closestLinearAxis(
      state, viewportPosition, mouse, axisLengthWorld, endpoints, origin);

  for (int axisIndex = 0; axisIndex < 3; ++axisIndex) {
    const GizmoAxis axis = static_cast<GizmoAxis>(axisIndex);

    const ProjectedPoint &endpoint =
        endpoints[static_cast<std::size_t>(axisIndex)];

    if (!endpoint.valid) {
      continue;
    }

    const bool active = editorInteraction.activeAxis == axis ||
                        (!editorInteraction.draggingGizmo && hovered == axis);

    setAxisDrawColor(renderer, axis, active);

    SDL_RenderLine(renderer, origin.screen.x, origin.screen.y,
                   endpoint.screen.x, endpoint.screen.y);

    const float halfSize = scaleMode ? 5.0f : 4.0f;

    const SDL_FRect handle{endpoint.screen.x - halfSize,
                           endpoint.screen.y - halfSize, halfSize * 2.0f,
                           halfSize * 2.0f};

    SDL_RenderFillRect(renderer, &handle);
  }
}

void drawRotateGizmoSdl(SDL_Renderer *renderer, CacheExplorerState &state,
                        const ImVec2 &viewportPosition) {
  if (renderer == nullptr || !state.showViewportGizmo) {
    return;
  }

  const ProjectedPoint origin =
      projectWorld(state, viewportPosition, state.modelTransform.position);

  if (!origin.valid) {
    return;
  }

  const float radius = worldUnitsPerPixel(state, origin.depth) * 68.0f;

  std::array<std::vector<ImVec2>, 3> rings;

  for (int axisIndex = 0; axisIndex < 3; ++axisIndex) {
    rings[static_cast<std::size_t>(axisIndex)] = projectedRing(
        state, viewportPosition, static_cast<GizmoAxis>(axisIndex), radius);
  }

  const ImVec2 mouse = ImGui::GetIO().MousePos;

  GizmoAxis hovered = GizmoAxis::None;

  float closestDistance = 9.0f;

  for (int axisIndex = 0; axisIndex < 3; ++axisIndex) {
    const float distance =
        distanceToPolyline(mouse, rings[static_cast<std::size_t>(axisIndex)]);

    if (distance < closestDistance) {
      closestDistance = distance;

      hovered = static_cast<GizmoAxis>(axisIndex);
    }
  }

  for (int axisIndex = 0; axisIndex < 3; ++axisIndex) {
    const GizmoAxis axis = static_cast<GizmoAxis>(axisIndex);

    const bool active = editorInteraction.activeAxis == axis ||
                        (!editorInteraction.draggingGizmo && hovered == axis);

    setAxisDrawColor(renderer, axis, active);

    const std::vector<ImVec2> &ring =
        rings[static_cast<std::size_t>(axisIndex)];

    for (std::size_t index = 1; index < ring.size(); ++index) {
      SDL_RenderLine(renderer, ring[index - 1].x, ring[index - 1].y,
                     ring[index].x, ring[index].y);
    }
  }
}

void drawEditorOverlaySdl(SDL_Renderer *renderer, CacheExplorerState &state) {
  if (renderer == nullptr || !state.activeRenderModel) {
    return;
  }

  const SDL_Rect clip{state.viewportX, state.viewportY, state.viewportWidth,
                      state.viewportHeight};

  SDL_SetRenderClipRect(renderer, &clip);

  const ImVec2 viewportPosition{static_cast<float>(state.viewportX),
                                static_cast<float>(state.viewportY)};

  drawEditorGridSdl(renderer, state, viewportPosition);

  if (!state.readOnlyViewer && state.showViewportGizmo &&
      !state.selection.key.starts_with("forge/shared-model/")) {
    switch (state.viewportGizmoMode) {
    case ViewportGizmoMode::Move:
      drawLinearGizmoSdl(renderer, state, viewportPosition, false);
      break;

    case ViewportGizmoMode::Rotate:
      drawRotateGizmoSdl(renderer, state, viewportPosition);
      break;

    case ViewportGizmoMode::Scale:
      drawLinearGizmoSdl(renderer, state, viewportPosition, true);
      break;
    }
  }

  SDL_SetRenderClipRect(renderer, nullptr);
}

void renderCheckerboard(SDL_Renderer *renderer, const CacheExplorerState &state,
                        int cellSize = 16) {
  cellSize = std::max(cellSize, 1);

  for (int y = 0; y < state.viewportHeight; y += cellSize) {
    for (int x = 0; x < state.viewportWidth; x += cellSize) {
      const bool light = (x / cellSize + y / cellSize) % 2 == 0;

      const std::uint8_t color = light ? 180 : 130;

      SDL_SetRenderDrawColor(renderer, color, color, color, 255);

      const SDL_FRect cell{
          static_cast<float>(state.viewportX + x),
          static_cast<float>(state.viewportY + y),
          static_cast<float>(std::min(cellSize, state.viewportWidth - x)),
          static_cast<float>(std::min(cellSize, state.viewportHeight - y))};

      SDL_RenderFillRect(renderer, &cell);
    }
  }
}

void renderImage(SDL_Renderer *renderer, const CacheExplorerState &state,
                 std::uint32_t imageWidth, std::uint32_t imageHeight,
                 std::span<const std::uint8_t> rgba,
                 const TextureViewOptions *textureOptions = nullptr) {
  if (imageWidth == 0 || imageHeight == 0 || rgba.empty()) {
    return;
  }

  const SDL_Rect clip{state.viewportX, state.viewportY, state.viewportWidth,
                      state.viewportHeight};

  SDL_SetRenderClipRect(renderer, &clip);

  if (textureOptions == nullptr || textureOptions->showCheckerboard) {
    renderCheckerboard(renderer, state,
                       textureOptions == nullptr ? 16
                                                 : textureOptions->checkerSize);
  } else {
    const auto &canvasColor = ui::themePalette().viewportBackground;

    SDL_SetRenderDrawColor(renderer, canvasColor[0], canvasColor[1],
                           canvasColor[2], canvasColor[3]);

    const SDL_FRect background{static_cast<float>(state.viewportX),
                               static_cast<float>(state.viewportY),
                               static_cast<float>(state.viewportWidth),
                               static_cast<float>(state.viewportHeight)};

    SDL_RenderFillRect(renderer, &background);
  }

  if (state.imageCanvas && state.imageCanvas->preview &&
      state.imageCanvas->preview->width == imageWidth && state.imageCanvas->preview->height == imageHeight)
    rgba = state.imageCanvas->preview->bytes();

  const auto* pixelData = rgba.data();

  std::vector<std::uint8_t> filteredPixels;

  if (textureOptions != nullptr) {
    filteredPixels.assign(rgba.begin(), rgba.end());

    for (std::size_t offset = 0; offset < filteredPixels.size(); offset += 4) {
      auto* pixel = &filteredPixels[offset];
      if (textureOptions->alphaOnly) {
        const std::uint8_t alpha = pixel[3];

        pixel[0] = alpha;
        pixel[1] = alpha;
        pixel[2] = alpha;
        pixel[3] = 255;

        continue;
      }

      if (!textureOptions->showRed) {
        pixel[0] = 0;
      }

      if (!textureOptions->showGreen) {
        pixel[1] = 0;
      }

      if (!textureOptions->showBlue) {
        pixel[2] = 0;
      }

      if (!textureOptions->showAlpha) {
        pixel[3] = 255;
      }
    }

    pixelData = filteredPixels.data();
  }

  SDL_Texture *texture =
      SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32,
                        SDL_TEXTUREACCESS_STATIC, imageWidth, imageHeight);

  if (texture == nullptr) {
    SDL_SetRenderClipRect(renderer, nullptr);

    return;
  }

  SDL_UpdateTexture(
      texture, nullptr, pixelData,
      static_cast<int>(imageWidth * 4));

  SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND);

  SDL_SetTextureScaleMode(texture, textureOptions != nullptr &&
                                           !textureOptions->nearestSampling
                                       ? SDL_SCALEMODE_LINEAR
                                       : SDL_SCALEMODE_NEAREST);

  float scale = 1.0f;

  if (state.imageCanvas) {
    scale = state.imageCanvas->scale;
  } else if (textureOptions == nullptr ||
      textureOptions->zoomMode == TextureZoomMode::Fit) {
    scale = std::min(static_cast<float>(state.viewportWidth) / imageWidth,
                     static_cast<float>(state.viewportHeight) / imageHeight);

    if (scale >= 1.0f) {
      scale = std::floor(scale);
    }

    scale = std::max(scale, 0.01f);
  } else {
    scale = textureOptions->fixedScale();
  }

  const float width = imageWidth * scale;

  const float height = imageHeight * scale;

  const SDL_FRect destination{
      state.viewportX + (state.imageCanvas ? state.imageCanvas->left : (state.viewportWidth - width) / 2.0f),
      state.viewportY + (state.imageCanvas ? state.imageCanvas->top : (state.viewportHeight - height) / 2.0f), width, height};

  SDL_RenderTexture(renderer, texture, nullptr, &destination);

  if (((textureOptions && textureOptions->showPixelGrid) || (state.imageCanvas && state.imageCanvas->grid)) &&
      scale >= 6.0f) {
    SDL_SetRenderDrawColor(renderer, 255, 255, 255, 55);

    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);

    for (std::uint32_t x = 0; x <= imageWidth; ++x) {
      const float lineX = destination.x + static_cast<float>(x) * scale;

      SDL_RenderLine(renderer, lineX, destination.y, lineX,
                     destination.y + destination.h);
    }

    for (std::uint32_t y = 0; y <= imageHeight; ++y) {
      const float lineY = destination.y + static_cast<float>(y) * scale;

      SDL_RenderLine(renderer, destination.x, lineY,
                     destination.x + destination.w, lineY);
    }

    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_NONE);
  }

  if (textureOptions != nullptr && textureOptions->showBorder) {
    SDL_SetRenderDrawColor(renderer, 235, 235, 235, 210);

    SDL_RenderRect(renderer, &destination);
  }

  SDL_DestroyTexture(texture);

  SDL_SetRenderClipRect(renderer, nullptr);
}

struct ModelDebugPoint {
  float x = 0.0f;
  float y = 0.0f;
  float depth = 0.0f;
  bool visible = false;
};

eld::math::Vec3 toGraphicsPosition(const eld::assets::model::Vertex &vertex) {
  return {vertex.x, -vertex.y, vertex.z};
}

ModelDebugPoint projectModelPoint(const eld::math::Vec3 &point,
                                  const CacheExplorerState &state,
                                  const eld::math::Mat4 &modelMatrix,
                                  const eld::math::Mat4 &viewMatrix,
                                  const eld::math::Mat4 &projectionMatrix) {
  const eld::math::Vec3 worldPoint = modelMatrix.transformPoint(point);

  const eld::render::ScreenPoint projected = eld::render::projectPoint(
      worldPoint, viewMatrix, projectionMatrix, state.camera);

  return {static_cast<float>(state.viewportX) + projected.x,
          static_cast<float>(state.viewportY) + projected.y, projected.depth,
          std::isfinite(projected.x) && std::isfinite(projected.y) &&
              projected.depth > state.camera.nearPlane &&
              projected.depth < state.camera.farPlane};
}

std::vector<ModelDebugPoint>
projectModelVertices(const eld::assets::model::Model &mesh,
                     const CacheExplorerState &state) {
  const eld::math::Mat4 modelMatrix =
      eld::render::buildModelMatrix(state.modelTransform);

  const eld::math::Mat4 viewMatrix = eld::render::buildViewMatrix(state.camera);

  const eld::math::Mat4 projectionMatrix =
      eld::render::buildProjectionMatrix(state.camera);

  std::vector<ModelDebugPoint> result;

  result.reserve(mesh.vertices.size());

  for (const eld::assets::model::Vertex &vertex : mesh.vertices) {
    result.push_back(projectModelPoint(toGraphicsPosition(vertex), state,
                                       modelMatrix, viewMatrix,
                                       projectionMatrix));
  }

  return result;
}

void renderModelWireframe(SDL_Renderer *renderer,
                          const eld::assets::model::Model &mesh,
                          const CacheExplorerState &state) {
  const std::vector<ModelDebugPoint> points = projectModelVertices(mesh, state);

  SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);

  SDL_SetRenderDrawColor(renderer, 245, 245, 245, 155);

  std::size_t drawn = 0;

  for (const eld::assets::model::Face &face : mesh.faces) {
    if (face.a >= points.size() || face.b >= points.size() ||
        face.c >= points.size()) {
      continue;
    }

    const ModelDebugPoint &a = points[face.a];

    const ModelDebugPoint &b = points[face.b];

    const ModelDebugPoint &c = points[face.c];

    if (!a.visible || !b.visible || !c.visible) {
      continue;
    }

    SDL_RenderLine(renderer, a.x, a.y, b.x, b.y);

    SDL_RenderLine(renderer, b.x, b.y, c.x, c.y);

    SDL_RenderLine(renderer, c.x, c.y, a.x, a.y);

    if (++drawn >= 6000) {
      break;
    }
  }

  SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_NONE);
}

void renderModelVertices(SDL_Renderer *renderer,
                         const eld::assets::model::Model &mesh,
                         const CacheExplorerState &state) {
  const std::vector<ModelDebugPoint> points = projectModelVertices(mesh, state);

  SDL_SetRenderDrawColor(renderer, 255, 210, 70, 255);

  for (const ModelDebugPoint &point : points) {
    if (!point.visible) {
      continue;
    }

    const SDL_FRect marker{point.x - 1.5f, point.y - 1.5f, 3.0f, 3.0f};

    SDL_RenderFillRect(renderer, &marker);
  }
}

void renderModelBounds(SDL_Renderer *renderer,
                       const eld::assets::model::Model &mesh,
                       const CacheExplorerState &state) {
  if (mesh.vertices.empty()) {
    return;
  }

  eld::math::Vec3 minimum = toGraphicsPosition(mesh.vertices.front());

  eld::math::Vec3 maximum = minimum;

  for (const eld::assets::model::Vertex &vertex : mesh.vertices) {
    const eld::math::Vec3 point = toGraphicsPosition(vertex);

    minimum.x = std::min(minimum.x, point.x);

    minimum.y = std::min(minimum.y, point.y);

    minimum.z = std::min(minimum.z, point.z);

    maximum.x = std::max(maximum.x, point.x);

    maximum.y = std::max(maximum.y, point.y);

    maximum.z = std::max(maximum.z, point.z);
  }

  const eld::math::Mat4 modelMatrix =
      eld::render::buildModelMatrix(state.modelTransform);

  const eld::math::Mat4 viewMatrix = eld::render::buildViewMatrix(state.camera);

  const eld::math::Mat4 projectionMatrix =
      eld::render::buildProjectionMatrix(state.camera);

  const std::array<eld::math::Vec3, 8> corners{
      eld::math::Vec3{minimum.x, minimum.y, minimum.z},
      eld::math::Vec3{maximum.x, minimum.y, minimum.z},
      eld::math::Vec3{maximum.x, maximum.y, minimum.z},
      eld::math::Vec3{minimum.x, maximum.y, minimum.z},
      eld::math::Vec3{minimum.x, minimum.y, maximum.z},
      eld::math::Vec3{maximum.x, minimum.y, maximum.z},
      eld::math::Vec3{maximum.x, maximum.y, maximum.z},
      eld::math::Vec3{minimum.x, maximum.y, maximum.z}};

  std::array<ModelDebugPoint, 8> projected;

  for (std::size_t index = 0; index < corners.size(); ++index) {
    projected[index] = projectModelPoint(corners[index], state, modelMatrix,
                                         viewMatrix, projectionMatrix);
  }

  static const std::array<std::array<int, 2>, 12> Edges{{{{0, 1}},
                                                         {{1, 2}},
                                                         {{2, 3}},
                                                         {{3, 0}},
                                                         {{4, 5}},
                                                         {{5, 6}},
                                                         {{6, 7}},
                                                         {{7, 4}},
                                                         {{0, 4}},
                                                         {{1, 5}},
                                                         {{2, 6}},
                                                         {{3, 7}}}};

  SDL_SetRenderDrawColor(renderer, 80, 220, 255, 255);

  for (const auto &edge : Edges) {
    const ModelDebugPoint &a = projected[static_cast<std::size_t>(edge[0])];

    const ModelDebugPoint &b = projected[static_cast<std::size_t>(edge[1])];

    if (!a.visible || !b.visible) {
      continue;
    }

    SDL_RenderLine(renderer, a.x, a.y, b.x, b.y);
  }
}

void renderModelFaceNormals(
    SDL_Renderer* renderer,
    const eld::assets::model::Model& mesh,
    const CacheExplorerState& state
) {
    if (mesh.vertices.empty())
        return;

    const auto modelMatrix =
        eld::render::buildModelMatrix(state.modelTransform);

    const auto viewMatrix =
        eld::render::buildViewMatrix(state.camera);

    const auto projectionMatrix =
        eld::render::buildProjectionMatrix(state.camera);

    auto minimum = toGraphicsPosition(mesh.vertices.front());
    auto maximum = minimum;

    for (const auto& vertex : mesh.vertices) {
        const auto p = toGraphicsPosition(vertex);

        minimum.x = std::min(minimum.x, p.x);
        minimum.y = std::min(minimum.y, p.y);
        minimum.z = std::min(minimum.z, p.z);

        maximum.x = std::max(maximum.x, p.x);
        maximum.y = std::max(maximum.y, p.y);
        maximum.z = std::max(maximum.z, p.z);
    }

    const float length = std::max({
        maximum.x - minimum.x,
        maximum.y - minimum.y,
        maximum.z - minimum.z,
        1.f
    }) * 0.035f;

    SDL_SetRenderDrawBlendMode(
        renderer, SDL_BLENDMODE_BLEND);

    SDL_SetRenderDrawColor(
        renderer, 100, 205, 165, 220);

    // Uniform sampling for unusually large meshes.
    const std::size_t stride = std::max<std::size_t>(
        1, (mesh.faces.size() + 5999) / 6000);

    for (std::size_t i = 0;
         i < mesh.faces.size(); i += stride) {

        const auto& face = mesh.faces[i];

        if (face.a >= mesh.vertices.size() ||
            face.b >= mesh.vertices.size() ||
            face.c >= mesh.vertices.size())
            continue;

        const auto a =
            toGraphicsPosition(mesh.vertices[face.a]);
        const auto b =
            toGraphicsPosition(mesh.vertices[face.b]);
        const auto c =
            toGraphicsPosition(mesh.vertices[face.c]);

        const auto ab = b - a;
        const auto ac = c - a;

        const eld::math::Vec3 normal{
            ab.y * ac.z - ab.z * ac.y,
            ab.z * ac.x - ab.x * ac.z,
            ab.x * ac.y - ab.y * ac.x
        };

        const float magnitude = std::sqrt(
            normal.x * normal.x +
            normal.y * normal.y +
            normal.z * normal.z);

        if (!std::isfinite(magnitude) ||
            magnitude <= 0.000001f)
            continue;

        const auto center = (a + b + c) * (1.f / 3.f);

        const auto tip =
            center + normal * (length / magnitude);

        const auto start = projectModelPoint(
            center, state, modelMatrix,
            viewMatrix, projectionMatrix);

        const auto end = projectModelPoint(
            tip, state, modelMatrix,
            viewMatrix, projectionMatrix);

        if (!start.visible || !end.visible)
            continue;

        SDL_RenderLine(
            renderer,
            start.x, start.y,
            end.x, end.y);
    }

    SDL_SetRenderDrawBlendMode(
        renderer, SDL_BLENDMODE_NONE);
}

void renderDocumentOverlays(SDL_Renderer* renderer,const eld::render::RenderModel& model,
                            const eld::render::Pose* pose,const CacheExplorerState& state,const ModelViewOptions& options) {
    const bool highlight=state.readOnlyViewer && state.viewerHighlightEnabled &&
        (!state.viewerHighlightedFaces.empty() || state.viewerSelectedFace>=0);
    if (!options.showWireframe && !options.showVertices && !options.showBounds && !options.showFaceNormals && !highlight) return;
    const std::set<std::uint32_t> selected(state.viewerHighlightedFaces.begin(),state.viewerHighlightedFaces.end());
    if (pose && pose->meshes().size()!=model.meshes.size()) pose=nullptr;
    const auto& bounds=pose?pose->bounds():model.bounds;
    const auto modelMatrix=eld::render::buildModelMatrix(state.modelTransform);
    const auto viewMatrix=eld::render::buildViewMatrix(state.camera);
    const auto projectionMatrix=eld::render::buildProjectionMatrix(state.camera);
    const auto project=[&](const eld::math::Vec3& p){return projectModelPoint(p,state,modelMatrix,viewMatrix,projectionMatrix);};
    const auto line=[&](const ModelDebugPoint& a,const ModelDebugPoint& b){
        if (a.visible && b.visible) SDL_RenderLine(renderer,a.x,a.y,b.x,b.y);
    };
    SDL_SetRenderDrawBlendMode(renderer,SDL_BLENDMODE_BLEND);
    if (bounds && options.showBounds) {
        const auto& b=*bounds;
        std::array<ModelDebugPoint,8> corners;
        for (unsigned i=0;i<8;++i) corners[i]=project({i&1?b.maximum.x:b.minimum.x,
            i&2?b.maximum.y:b.minimum.y,i&4?b.maximum.z:b.minimum.z});
        SDL_SetRenderDrawColor(renderer,120,210,245,220);
        for (unsigned i=0;i<8;++i) for (unsigned bit:{1u,2u,4u}) if (!(i&bit)) line(corners[i],corners[i|bit]);
    }
    const float normalLength=bounds?std::max((bounds->maximum-bounds->minimum).length(),1.f)*.025f:1.f;
    for (std::size_t meshIndex=0;meshIndex<model.meshes.size();++meshIndex) {
        const auto& mesh=model.meshes[meshIndex];
        const auto deformed=pose?eld::render::deformVertices(mesh,pose->meshes()[meshIndex]):std::vector<eld::render::RenderVertex>{};
        const auto& vertices=pose?deformed:mesh.vertices;
        if (options.showVertices || options.showWireframe || highlight) {
            std::vector<ModelDebugPoint> points; points.reserve(vertices.size());
            for (const auto& vertex:vertices) points.push_back(project(vertex.position));
            if (options.showWireframe) {
                SDL_SetRenderDrawColor(renderer,245,245,245,155);
                const auto stride=std::max<std::size_t>(1,(mesh.indices.size()/3+5999)/6000);
                for (std::size_t i=0;i+2<mesh.indices.size();i+=3*stride) {
                    const auto a=mesh.indices[i],b=mesh.indices[i+1],c=mesh.indices[i+2];
                    if (a>=points.size() || b>=points.size() || c>=points.size()) continue;
                    line(points[a],points[b]); line(points[b],points[c]); line(points[c],points[a]);
                }
            }
            if (options.showVertices) {
                SDL_SetRenderDrawColor(renderer,255,210,70,255);
                std::set<std::uint32_t> shown;
                for (std::size_t i=0;i<points.size();++i) {
                    if (mesh.sourceVertexIds.size()==points.size() && !shown.insert(mesh.sourceVertexIds[i]).second) continue;
                    if (!points[i].visible) continue;
                    const SDL_FRect marker{points[i].x-1.5f,points[i].y-1.5f,3,3};
                    SDL_RenderFillRect(renderer,&marker);
                }
            }
            // A posed native mesh keeps its source-face mapping. Project the
            // actual deformed triangle instead of drawing the rest-pose part.
            if (highlight) for (std::size_t i=0;i<mesh.sourceFaceIds.size() && i*3+2<mesh.indices.size();++i) {
                const auto face=mesh.sourceFaceIds[i];
                if (!selected.contains(face) && (state.viewerSelectedFace<0 || face!=static_cast<std::uint32_t>(state.viewerSelectedFace))) continue;
                const auto ia=mesh.indices[i*3],ib=mesh.indices[i*3+1],ic=mesh.indices[i*3+2];
                if (ia>=points.size() || ib>=points.size() || ic>=points.size()) continue;
                const auto a=points[ia],b=points[ib],c=points[ic];
                if (!a.visible || !b.visible || !c.visible) continue;
                SDL_Vertex triangle[3]{};
                triangle[0].position={a.x,a.y};triangle[1].position={b.x,b.y};triangle[2].position={c.x,c.y};
                for (auto& v:triangle) v.color={state.viewerHighlightColor[0],state.viewerHighlightColor[1],
                    state.viewerHighlightColor[2],state.viewerHighlightOpacity};
                SDL_RenderGeometry(renderer,nullptr,triangle,3,nullptr,0);
                SDL_SetRenderDrawColor(renderer,static_cast<Uint8>(state.viewerHighlightColor[0]*255.f),
                    static_cast<Uint8>(state.viewerHighlightColor[1]*255.f),
                    static_cast<Uint8>(state.viewerHighlightColor[2]*255.f),255);
                line(a,b);line(b,c);line(c,a);
            }
        }
        if (options.showFaceNormals) {
            SDL_SetRenderDrawColor(renderer,100,205,165,220);
            const auto stride=std::max<std::size_t>(1,(mesh.indices.size()/3+5999)/6000);
            for (std::size_t i=0;i+2<mesh.indices.size();i+=3*stride) {
                const auto ia=mesh.indices[i],ib=mesh.indices[i+1],ic=mesh.indices[i+2];
                if (ia>=vertices.size() || ib>=vertices.size() || ic>=vertices.size()) continue;
                const auto a=vertices[ia].position,b=vertices[ib].position,c=vertices[ic].position;
                const auto normal=(b-a).cross(c-a);
                const float magnitude=normal.length();
                if (!std::isfinite(magnitude) || magnitude<=1e-6f) continue;
                const auto center=(a+b+c)*(1.f/3.f);
                line(project(center),project(center+normal*(normalLength/magnitude)));
            }
        }
    }
    SDL_SetRenderDrawBlendMode(renderer,SDL_BLENDMODE_NONE);
}

void renderHighlightedFace(
    SDL_Renderer* renderer,
    const eld::assets::model::Model& mesh,
    const CacheExplorerState& state,
    std::size_t index
) {
    if (!state.readOnlyViewer)
        return;

    if (index >= mesh.faces.size())
        return;

    const auto& face = mesh.faces[index];

    if (face.a >= mesh.vertices.size() ||
        face.b >= mesh.vertices.size() ||
        face.c >= mesh.vertices.size())
        return;

    const auto modelMatrix =
        eld::render::buildModelMatrix(state.modelTransform);

    const auto viewMatrix =
        eld::render::buildViewMatrix(state.camera);

    const auto projectionMatrix =
        eld::render::buildProjectionMatrix(state.camera);

    const auto project = [&](std::size_t vertex) {
        return projectModelPoint(
            toGraphicsPosition(mesh.vertices[vertex]),
            state, modelMatrix,
            viewMatrix, projectionMatrix);
    };

    const auto a = project(face.a);
    const auto b = project(face.b);
    const auto c = project(face.c);

    if (!a.visible || !b.visible || !c.visible)
        return;

    SDL_Vertex triangle[3]{};

    triangle[0].position = {a.x, a.y};
    triangle[1].position = {b.x, b.y};
    triangle[2].position = {c.x, c.y};

    for (auto& vertex : triangle)
        vertex.color = {
            state.viewerHighlightColor[0],
            state.viewerHighlightColor[1],
            state.viewerHighlightColor[2],
            state.viewerHighlightOpacity
        };

    SDL_SetRenderDrawBlendMode(
        renderer, SDL_BLENDMODE_BLEND);

    SDL_RenderGeometry(
        renderer, nullptr, triangle, 3, nullptr, 0);

    SDL_SetRenderDrawColor(
        renderer,
        static_cast<Uint8>(state.viewerHighlightColor[0]*255.f),
        static_cast<Uint8>(state.viewerHighlightColor[1]*255.f),
        static_cast<Uint8>(state.viewerHighlightColor[2]*255.f),
        255);

    SDL_RenderLine(renderer, a.x, a.y, b.x, b.y);
    SDL_RenderLine(renderer, b.x, b.y, c.x, c.y);
    SDL_RenderLine(renderer, c.x, c.y, a.x, a.y);

    if (state.viewerHighlightedFaces.empty())
    for (const auto& p : {a, b, c}) {
        const SDL_FRect marker{
            p.x - 2.f, p.y - 2.f, 4.f, 4.f
        };

        SDL_RenderFillRect(renderer, &marker);
    }

    SDL_SetRenderDrawBlendMode(
        renderer, SDL_BLENDMODE_NONE);
}

void renderModelOverlays(SDL_Renderer *renderer,
                         const eld::assets::model::Model &mesh,
                         const CacheExplorerState &state,
                         const ModelViewOptions &options) {
  if (!state.activePose && options.showWireframe) {
    renderModelWireframe(renderer, mesh, state);
  }

  if (!state.activePose && state.readOnlyViewer && options.showFaceNormals) {
    renderModelFaceNormals(renderer, mesh, state);
  }

  if (!state.activePose && options.showVertices) {
    renderModelVertices(renderer, mesh, state);
  }

  if (!state.activePose && options.showBounds) {
    renderModelBounds(renderer, mesh, state);
  }

  if (state.readOnlyViewer) {
    if (state.viewerHighlightEnabled) {
      for (const auto index : state.viewerHighlightedFaces)
        renderHighlightedFace(renderer,mesh,state,index);
    }

    if (state.viewerSelectedFace >= 0)
      renderHighlightedFace(
          renderer,mesh,state,
          static_cast<std::size_t>(
              state.viewerSelectedFace));
  }
}

void renderInterfaceText(SDL_Renderer *renderer,
                         const eld::interface::WidgetDefinition &widget, int x, int y,
                         int width) {
  const std::string &text =
      widget.text.empty() ? widget.secondaryText : widget.text;

  if (text.empty()) {
    return;
  }

  int lineY = y;

  for (const std::string &line : splitText(text)) {
    int lineX = x;

    if (widget.centeredText) {
      const int textWidth = static_cast<int>(line.size()) * DebugFontWidth;

      lineX = x + (width - textWidth) / 2;
    }

    if (widget.textShadow) {
      SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);

      SDL_RenderDebugText(renderer, static_cast<float>(lineX + 1),
                          static_cast<float>(lineY + 1), line.c_str());
    }

    setInterfaceDrawColor(renderer, widget.color);

    SDL_RenderDebugText(renderer, static_cast<float>(lineX),
                        static_cast<float>(lineY), line.c_str());

    lineY += DebugFontHeight;
  }
}

void renderInterfaceSprite(SDL_Renderer *renderer,
                           const eld::interface::WidgetDefinition &widget, int x,
                           int y, InterfaceSpriteCache &spriteCache) {
  const std::string &spriteText =
      widget.sprite.empty() ? widget.secondarySprite : widget.sprite;

  SpriteTexture *texture = spriteCache.find(spriteText);

  if (texture == nullptr || texture->texture == nullptr) {
    return;
  }

  const SDL_FRect destination{static_cast<float>(x), static_cast<float>(y),
                              static_cast<float>(texture->width),
                              static_cast<float>(texture->height)};

  SDL_RenderTexture(renderer, texture->texture, nullptr, &destination);
}

void renderInterfaceInventory(SDL_Renderer *renderer,
                              const eld::interface::WidgetDefinition &widget, int x,
                              int y, InterfaceSpriteCache &spriteCache) {
  for (const eld::interface::WidgetSpriteSlot &slot : widget.inventorySprites) {
    SpriteTexture *texture = spriteCache.find(slot.sprite);

    if (texture == nullptr || texture->texture == nullptr) {
      continue;
    }

    const auto [offsetX,offsetY] = InterfaceView::inventoryOffset(widget,slot);
    const SDL_FRect destination{static_cast<float>(x + offsetX),
                                static_cast<float>(y + offsetY),
                                static_cast<float>(texture->width),
                                static_cast<float>(texture->height)};

    SDL_RenderTexture(renderer, texture->texture, nullptr, &destination);
  }

}

void drawSoftwarePixels(SDL_Renderer *renderer, const eld::render::ColorBuffer &pixels,
                        int x, int y) {
  const int width = static_cast<int>(pixels.width());
  const int height = static_cast<int>(pixels.height());
  if (width == 0 || height == 0) {
    return;
  }

  static_assert(sizeof(eld::render::ColorPixel) == 4);
  const std::unique_ptr<SDL_Texture, decltype(&SDL_DestroyTexture)> texture(
      SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STREAMING,
                        width, height),
      SDL_DestroyTexture);
  if (!texture) {
    return;
  }

  SDL_SetTextureBlendMode(texture.get(), SDL_BLENDMODE_BLEND);
  SDL_SetTextureScaleMode(texture.get(), SDL_SCALEMODE_NEAREST);
  if (!SDL_UpdateTexture(texture.get(), nullptr, pixels.data(),
                         width * static_cast<int>(sizeof(eld::render::ColorPixel)))) {
    return;
  }

  const SDL_FRect destination{static_cast<float>(x), static_cast<float>(y),
                              static_cast<float>(width), static_cast<float>(height)};
  SDL_RenderTexture(renderer, texture.get(), nullptr, &destination);
}

float interfaceVerticalFov(float focalLength) {
  return 2.0f * std::atan(static_cast<float>(InterfaceModelRenderTargetSize) /
                          (2.0f * focalLength));
}

void renderInterfaceModel(SDL_Renderer *renderer,
                          const InterfaceViewState &viewState,
                          const InterfaceViewNode &node, int x, int y,
                          eld::graphics::ModelLibrary &modelLibrary) {
  if (!node.model.has_value()) {
    return;
  }

  try {
    const auto renderModel =
        modelLibrary.get(node.model->modelId);

    eld::render::RenderObject object;

    object.model = renderModel;

    object.transform.rotation = node.model->rotation;

    object.transform.position = {0.0f, 0.0f, node.model->depth};

    eld::render::RenderScene scene;

    scene.camera.position = {0.0f, 0.0f, 0.0f};

    scene.camera.rotation = {0.0f, 0.0f, 0.0f};

    scene.camera.verticalFov =
        interfaceVerticalFov(viewState.modelProjectionFocalLength);

    scene.camera.nearPlane = 1.0f;
    scene.camera.farPlane = 10000.0f;

    scene.camera.viewportWidth = InterfaceModelRenderTargetSize;

    scene.camera.viewportHeight = InterfaceModelRenderTargetSize;

    scene.objects.push_back(object);

    const PixelSize size = widgetPixelSize(*node.widget);

    const auto frame = eld::render::SoftwareRenderer{}.render(
        scene, {0, 0, 0, 0});

    drawSoftwarePixels(
        renderer, frame.color(),
        x + size.width / 2 - InterfaceModelRenderTargetSize / 2,
        y + size.height / 2 - InterfaceModelRenderTargetSize / 2);
  } catch (const std::exception &) {
    return;
  }
}

const char *interfaceWidgetTypeName(std::uint8_t type) {
  switch (type) {
  case 0:
    return "container";

  case 1:
    return "unused";

  case 2:
    return "inventory";

  case 3:
    return "rectangle";

  case 4:
    return "text";

  case 5:
    return "sprite";

  case 6:
    return "model";

  case 7:
    return "item-list";

  case 8:
    return "tooltip";

  default:
    return "unknown";
  }
}

void renderInterfaceNode(SDL_Renderer *renderer,
                         const InterfaceViewState &viewState,
                         const InterfaceViewNode &node, int parentX,
                         int parentY, const SDL_Rect &clip,
                         InterfaceSpriteCache &spriteCache,
                         eld::graphics::ModelLibrary &modelLibrary,
                         const InterfaceViewOptions &options) {
  const auto& widget = *node.widget;
  if (widget.hidden && !options.showHiddenWidgets) {
    return;
  }

  const int x = parentX + node.x;

  const int y = parentY + node.y;

  const PixelSize size = widgetPixelSize(widget);

  SDL_SetRenderClipRect(renderer, &clip);

  switch (widget.type) {
  case 2:
  case 7: {
    if (!(widget.type == 2 ? options.showInventories : options.showItemLists)) break;
    // Inventory contents are live game data. Show the native layout, and
    // individual slots on the selected grid when it fits the preview budget.
    SDL_SetRenderDrawColor(renderer, 110, 160, 200, 130);
    const auto cells = static_cast<unsigned>(widget.width) * widget.height;
    if (&node == &viewState.root && cells && cells <= 512) {
      constexpr int slot = InterfaceView::SlotSize;
      const int dx = slot + (widget.type == 2 ? widget.inventoryPaddingX : widget.itemPaddingX);
      const int dy = slot + (widget.type == 2 ? widget.inventoryPaddingY : widget.itemPaddingY);
      for (int row = 0; row < widget.height; ++row) {
        for (int col = 0; col < widget.width; ++col) {
          const SDL_FRect rect{static_cast<float>(x + col * dx),
                               static_cast<float>(y + row * dy),slot,slot};
          SDL_RenderRect(renderer,&rect);
        }
      }
    } else {
      const SDL_FRect rect{static_cast<float>(x),static_cast<float>(y),
                           static_cast<float>(size.width),static_cast<float>(size.height)};
      SDL_RenderRect(renderer,&rect);
    }
    if (widget.type == 2) renderInterfaceInventory(renderer, widget, x, y, spriteCache);
    break;
  }

  case 3: {
    if (!options.showRectangles) {
      break;
    }

    setInterfaceDrawColor(renderer, widget.color, widget.opacity);

    const SDL_FRect rect{static_cast<float>(x), static_cast<float>(y),
                         static_cast<float>(size.width),
                         static_cast<float>(size.height)};

    if (widget.filled) {
      SDL_RenderFillRect(renderer, &rect);
    } else {
      SDL_RenderRect(renderer, &rect);
    }

    break;
  }

  case 4:
  case 8:
    if (options.showText) {
      renderInterfaceText(renderer, widget, x, y, size.width);
    }
    break;

  case 5:
    if (options.showSprites) {
      renderInterfaceSprite(renderer, widget, x, y, spriteCache);
    }
    break;

  case 6:
    if (options.showModels) {
      renderInterfaceModel(renderer, viewState, node, x, y, modelLibrary);
    }
    break;

  default:
    break;
  }

  SDL_Rect childClip = clip;

  if (widget.type == 0 && widget.width > 0 &&
      widget.height > 0) {
    const SDL_Rect containerRect{x, y, static_cast<int>(widget.width),
                                 static_cast<int>(widget.height)};

    const std::optional<SDL_Rect> clipped = intersectRects(clip, containerRect);

    if (!clipped.has_value()) {
      return;
    }

    childClip = *clipped;
  }

  for (const InterfaceViewNode &child : node.children) {
    if (options.showParentLinks &&
        (!child.widget->hidden || options.showHiddenWidgets)) {
      SDL_SetRenderClipRect(renderer, &childClip);

      SDL_SetRenderDrawColor(renderer, 120, 160, 255, 170);

      SDL_RenderLine(renderer, static_cast<float>(x), static_cast<float>(y),
                     static_cast<float>(x + child.x),
                     static_cast<float>(y + child.y));
    }

    renderInterfaceNode(renderer, viewState, child, x, y, childClip,
                        spriteCache, modelLibrary, options);

    SDL_SetRenderClipRect(renderer, &childClip);
  }

  SDL_SetRenderClipRect(renderer, &clip);

  const bool drawWidgetBounds =
      options.showWidgetBounds ||
      (options.showContainerBounds && widget.type == 0);

  if (drawWidgetBounds) {
    SDL_SetRenderDrawColor(renderer, widget.hidden ? 255 : 80,
                           widget.hidden ? 120 : 210, 255, 220);

    const SDL_FRect bounds{static_cast<float>(x), static_cast<float>(y),
                           static_cast<float>(size.width),
                           static_cast<float>(size.height)};

    SDL_RenderRect(renderer, &bounds);
  }

  if (options.showClipRegions && widget.type == 0 &&
      widget.width > 0 && widget.height > 0) {
    SDL_SetRenderDrawColor(renderer, 255, 180, 80, 210);

    const SDL_FRect clipBounds{
        static_cast<float>(childClip.x), static_cast<float>(childClip.y),
        static_cast<float>(childClip.w), static_cast<float>(childClip.h)};

    SDL_RenderRect(renderer, &clipBounds);
  }

  if (options.showScrollExtents && widget.type == 0 &&
      widget.scrollHeight > widget.height) {
    SDL_SetRenderDrawColor(renderer, 190, 110, 255, 200);

    const SDL_FRect scrollBounds{static_cast<float>(x), static_cast<float>(y),
                                 static_cast<float>(std::max(1, size.width)),
                                 static_cast<float>(widget.scrollHeight)};

    SDL_RenderRect(renderer, &scrollBounds);
  }

  if (options.showWidgetOrigins) {
    SDL_SetRenderDrawColor(renderer, 255, 100, 100, 230);

    SDL_RenderLine(renderer, static_cast<float>(x - 3), static_cast<float>(y),
                   static_cast<float>(x + 3), static_cast<float>(y));

    SDL_RenderLine(renderer, static_cast<float>(x), static_cast<float>(y - 3),
                   static_cast<float>(x), static_cast<float>(y + 3));
  }

  if (options.showWidgetIds || options.showWidgetTypes) {
    std::string label;

    if (options.showWidgetIds) {
      label = std::to_string(widget.id);
    }

    if (options.showWidgetTypes) {
      if (!label.empty()) {
        label += " ";
      }

      label += interfaceWidgetTypeName(widget.type);
    }

    SDL_SetRenderDrawColor(renderer, 255, 255, 255, 255);

    SDL_RenderDebugText(renderer, static_cast<float>(x + 2),
                        static_cast<float>(y + 2), label.c_str());
  }
}

void renderInterfaceView(SDL_Renderer *renderer,
                         const CacheExplorerState &state,
                         const InterfaceViewState &viewState,
                         eld::assets::image::SpriteStore &spriteStore,
                         eld::graphics::ModelLibrary &modelLibrary,
                         const InterfaceViewOptions &options) {
  const SDL_Rect viewportClip{state.viewportX, state.viewportY,
                              state.viewportWidth, state.viewportHeight};

  SDL_SetRenderClipRect(renderer, &viewportClip);

  SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);

  const int originX =
      state.viewportX + (state.viewportWidth - viewState.width) / 2;

  const int originY =
      state.viewportY + (state.viewportHeight - viewState.height) / 2;

  const SDL_FRect canvas{static_cast<float>(originX),
                         static_cast<float>(originY),
                         static_cast<float>(viewState.width),
                         static_cast<float>(viewState.height)};

  if (options.showGrid) {
    const int spacing = std::max(options.gridSpacing, 1);

    SDL_SetRenderDrawColor(renderer, 90, 90, 90, 120);

    // Generate lines only where the grid intersects the visible viewport.
    const auto firstGrid = [spacing](int origin, int start) {
      return std::max(1,(start - origin + spacing - 1) / spacing) * spacing;
    };
    const int endX = std::min(viewState.width,viewportClip.x + viewportClip.w - originX);
    const int endY = std::min(viewState.height,viewportClip.y + viewportClip.h - originY);
    for (int gridX = firstGrid(originX,viewportClip.x); gridX < endX; gridX += spacing) {
      SDL_RenderLine(renderer, static_cast<float>(originX + gridX),
                     static_cast<float>(originY),
                     static_cast<float>(originX + gridX),
                     static_cast<float>(originY + viewState.height));
    }

    for (int gridY = firstGrid(originY,viewportClip.y); gridY < endY; gridY += spacing) {
      SDL_RenderLine(renderer, static_cast<float>(originX),
                     static_cast<float>(originY + gridY),
                     static_cast<float>(originX + viewState.width),
                     static_cast<float>(originY + gridY));
    }
  }

  if (options.showCanvasBounds) {
    SDL_SetRenderDrawColor(renderer, 110, 110, 110, 255);

    SDL_RenderRect(renderer, &canvas);
  }

  InterfaceSpriteCache spriteCache(renderer, spriteStore);

  renderInterfaceNode(renderer, viewState, viewState.root, originX, originY,
                      viewportClip, spriteCache, modelLibrary, options);

  const char* note = nullptr;
  if (viewState.root.widget->hidden && !options.showHiddenWidgets)
    note = "Hidden widget. Enable HIDDEN to preview.";
  else if (viewState.truncated)
    note = "Widget preview truncated at layout limit.";
  else if (spriteCache.missing())
    note = "Some widget sprites are unavailable.";
  if (note) {
    SDL_SetRenderDrawColor(renderer, 230, 195, 135, 255);
    SDL_RenderDebugText(renderer, state.viewportX + 8.f, state.viewportY + 8.f, note);
  }
  SDL_SetRenderClipRect(renderer, nullptr);

  SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_NONE);
}

void renderMapToolbar(CacheExplorerState &state) {
  ImGui::TextUnformatted("PLANE");
  ImGui::SameLine();

  for (std::size_t plane = 0; plane < eld::world::Region::PlaneCount; ++plane) {
    if (plane != 0) {
      ImGui::SameLine();
    }

    const bool selected = state.mapPlane == plane;

    ImGui::PushID(static_cast<int>(plane));

    if (ImGui::Selectable(std::to_string(plane).c_str(), selected, 0,
                          ImVec2(32.0f, 0.0f))) {
      state.mapPlane = plane;
      state.selectedMapTile.reset();
      state.selectedMapLocationOrdinal.reset();
      state.mapViewportDirty = true;
    }

    ImGui::PopID();
  }

  ImGui::SameLine();
  ImGui::Spacing();
  ImGui::SameLine();

  if (ImGui::Checkbox("Terrain", &state.mapShowTerrain)) {
    if (!state.mapShowTerrain) {
      state.selectedMapTile.reset();
    }

    state.mapViewportDirty = true;
  }

  ImGui::SameLine();

  if (ImGui::Checkbox("Objects", &state.mapShowLocs)) {
    if (!state.mapShowLocs) {
      state.selectedMapLocationOrdinal.reset();
    }

    state.mapViewportDirty = true;
  }

  ImGui::SameLine();

  if (ImGui::Button("Reset view")) {
    resetMapView(state.mapPlane, state.mapYaw, state.mapPitch,
                 state.mapDistance);

    state.selectedMapTile.reset();
    state.selectedMapLocationOrdinal.reset();
    state.mapViewportDirty = true;
  }
}

struct MapProjectedPoint {
  ImVec2 screen{};
  float depth = 0.0f;
  bool valid = false;
};

struct MapProjectionContext {
  eld::math::Mat4 view;
  eld::math::Mat4 projection;
  eld::render::Camera camera;
  float viewportX = 0.0f;
  float viewportY = 0.0f;
  bool valid = false;
};

MapProjectionContext makeMapProjectionContext(const CacheExplorerState &state) {
  if (!state.activeMap.has_value()) {
    return {};
  }

  const MapViewState &viewState = *state.activeMap;

  return {eld::render::buildViewMatrix(viewState.scene.camera),
          eld::render::buildProjectionMatrix(viewState.scene.camera),
          viewState.scene.camera,
          static_cast<float>(state.viewportX),
          static_cast<float>(state.viewportY),
          true};
}

MapProjectedPoint projectMapLocalPoint(const MapProjectionContext &context,
                                       const eld::math::Vec3 &localPoint) {
  if (!context.valid) {
    return {};
  }

  const eld::render::ScreenPoint point = eld::render::projectPoint(
      localPoint, context.view, context.projection, context.camera);

  return {ImVec2(context.viewportX + point.x, context.viewportY + point.y),
          point.depth,
          point.depth >= context.camera.nearPlane &&
              point.depth <= context.camera.farPlane};
}

float mapScreenDistanceSquared(const ImVec2 &a, const ImVec2 &b) {
  const float dx = a.x - b.x;
  const float dy = a.y - b.y;
  return dx * dx + dy * dy;
}

void pickMapElement(CacheExplorerState &state,
                    const ImVec2 &mouse,
                    bool pickObjects = true) {
  if (!state.activeMap.has_value()) {
    return;
  }

  MapViewState &viewState = *state.activeMap;

  updateMapViewScene(
      viewState, state.mapPlane, state.mapShowTerrain, state.mapShowLocs,
      state.mapYaw, state.mapPitch, state.mapDistance,
      static_cast<std::uint32_t>(std::max(state.viewportWidth, 1)),
      static_cast<std::uint32_t>(std::max(state.viewportHeight, 1)));

  if (state.mapShowLocs && pickObjects) {
    const auto ordinal = pickMapLocation(viewState, state.mapPlane,
                                         mouse.x - state.viewportX, mouse.y - state.viewportY);
    if (ordinal) {
      state.selectedMapLocationOrdinal = ordinal;
      state.selectedMapTile.reset();
      return;
    }
  }

  if (!state.mapShowTerrain) {
    state.selectedMapLocationOrdinal.reset();
    state.selectedMapTile.reset();
    return;
  }

  const auto point = pickMapTerrain(viewState, state.mapPlane,
      mouse.x - state.viewportX, mouse.y - state.viewportY);
  state.selectedMapLocationOrdinal.reset();
  state.selectedMapTile.reset();
  if (point) {
    state.selectedMapTile = MapTileSelection{
        std::size_t(point->sourcePlane), point->x - viewState.worldBaseX(),
        point->y - viewState.worldBaseY()};
  }
}

// The map preview reflects scene Z. Draw the native corners in its north-positive
// basis, extending only the edge height for an adjacent region's brush preview.
void drawMapFootprint(const MapViewState& map, const MapProjectionContext& projection,
                      std::size_t plane, int x, int y, int width, int length,
                      ImU32 fill, ImU32 outline) {
  const auto& terrain = map.region.plane(plane).terrain();
  const auto corner = [&](int cx, int cy) {
    const auto height = terrain.corner({
        std::clamp(cx, 0, world::Terrain::Size),
        std::clamp(cy, 0, world::Terrain::Size)}).height;
    return projectMapLocalPoint(projection, {
        float(cx - MapCenterTiles), height, float(cy - MapCenterTiles)});
  };
  const auto sw = corner(x, y), se = corner(x + width, y);
  const auto ne = corner(x + width, y + length), nw = corner(x, y + length);
  if (!sw.valid || !se.valid || !ne.valid || !nw.valid) return;

  auto* draw = ImGui::GetWindowDrawList();
  draw->AddTriangleFilled(sw.screen, se.screen, ne.screen, fill);
  draw->AddTriangleFilled(ne.screen, nw.screen, sw.screen, fill);
  const ImVec2 points[] = {sw.screen, se.screen, ne.screen, nw.screen};
  if (outline) draw->AddPolyline(points, 4, outline, ImDrawFlags_Closed, 1.5f);
}

void drawMapHint(const ImVec2& mouse, const char* caption, bool warning = false) {
  auto* draw = ImGui::GetWindowDrawList();
  const auto size = ImGui::CalcTextSize(caption);
  const auto clip = draw->GetClipRectMax();
  const ImVec2 top{std::min(mouse.x + 16, clip.x - size.x - 16),
                   std::min(mouse.y + 18, clip.y - size.y - 12)};
  draw->AddRectFilled(top, {top.x + size.x + 12, top.y + size.y + 8},
                      IM_COL32(17, 24, 29, 230), 4.f);
  draw->AddText({top.x + 6, top.y + 4},
                warning ? IM_COL32(255, 170, 145, 255) : IM_COL32(220, 255, 235, 255),
                caption);
}

// Overlay is a view of the gameplay document, not native scenery geometry.
void renderGameplaySpawnInteraction(CacheExplorerState& state,bool hovered) {
    const auto& map=*state.activeMap;
    const auto origin=map.region.origin();
    const auto projection=makeMapProjectionContext(state);
    auto* draw=ImGui::GetWindowDrawList();
    auto& io=ImGui::GetIO();
    draw->PushClipRect(ImGui::GetItemRectMin(),ImGui::GetItemRectMax(),true);
    std::optional<GameplaySpawnKey> hit;
    float nearest=144.f;
    const auto sourceLayer=[&](int x,int y,int plane) {
        int layer=plane;
        for (int p=0;p<int(world::Region::PlaneCount);++p) {
            if (map.region.tile({origin.x+x,origin.y+y,p}).scenePlane==plane) layer=p;
        }
        return layer;
    };
    for (const auto& marker:state.gameplaySpawnMarkers) {
        const auto& tile=marker.key.tile;
        const int x=tile.x-origin.x,y=tile.y-origin.y;
        if (tile.plane!=int(state.mapPlane) || !world::Terrain::contains({x,y})) continue;
        const auto layer=sourceLayer(x,y,tile.plane);
        const auto local=map.tilePoint(layer,{x,y});
        const auto point=projectMapLocalPoint(projection,local);
        if (!point.valid) continue;
        const bool selected=state.gameplaySpawnSelection==marker.key;
        const auto color=selected?IM_COL32(255,225,95,255):IM_COL32(75,225,215,255);
        if (selected) {
            const auto bounds=[&](int radius,ImU32 outline) {
                if (!radius) return;
                const int x0=std::max(0,x-radius),y0=std::max(0,y-radius);
                const int x1=std::min(world::Terrain::Size,x+radius+1),y1=std::min(world::Terrain::Size,y+radius+1);
                drawMapFootprint(map,projection,layer,x0,y0,x1-x0,y1-y0,0,outline);
            };
            bounds(marker.leash,IM_COL32(255,180,80,230));
            bounds(marker.wander,IM_COL32(100,235,150,240));
        }
        draw->AddCircleFilled(point.screen,7,IM_COL32(20,30,40,240));
        draw->AddCircle(point.screen,7,color,16,2);
        const float angle=marker.facing*0.7853981634f;
        const auto end=projectMapLocalPoint(projection,local+math::Vec3{std::sin(angle)*0.8f,0,std::cos(angle)*0.8f});
        if (end.valid) draw->AddLine(point.screen,end.screen,color,2);
        draw->AddText({point.screen.x+9,point.screen.y-8},color,marker.label.c_str());
        const float dist=mapScreenDistanceSquared(io.MousePos,point.screen);
        if (hovered && dist<nearest) { nearest=dist; hit=marker.key; }
    }
    if (state.gameplaySpawnDestination && state.gameplaySpawnDestination->plane==int(state.mapPlane)) {
        const int x=state.gameplaySpawnDestination->x-origin.x,y=state.gameplaySpawnDestination->y-origin.y;
        if (world::Terrain::contains({x,y}))
            drawMapFootprint(map,projection,sourceLayer(x,y,int(state.mapPlane)),x,y,1,1,
                IM_COL32(50,190,225,65),IM_COL32(90,220,255,230));
    }
    const auto ground=[&](bool dropTarget=false) -> std::optional<world::TilePosition> {
        if ((!hovered && !dropTarget) || !state.mapShowTerrain) return {};
        const auto tile=pickMapTerrain(map,state.mapPlane,io.MousePos.x-state.viewportX,io.MousePos.y-state.viewportY);
        if (!tile) return {};
        return world::TilePosition{tile->x,tile->y,map.region.tile(*tile).scenePlane};
    };
    if (state.gameplaySpawnOwned && ImGui::BeginDragDropTarget()) {
        if (const auto* payload=ImGui::AcceptDragDropPayload("ELFORGE_NPC_SPAWN",ImGuiDragDropFlags_AcceptBeforeDelivery)) {
            if (payload->DataSize==sizeof(GameplaySpawnGesture)) {
                GameplaySpawnGesture gesture;
                std::memcpy(&gesture,payload->Data,sizeof(gesture));
                if (const auto tile=ground(true); tile && gesture.revision==state.gameplaySpawnRevision) {
                    drawMapFootprint(map,projection,sourceLayer(tile->x-origin.x,tile->y-origin.y,tile->plane),
                        tile->x-origin.x,tile->y-origin.y,1,1,IM_COL32(50,190,225,70),IM_COL32(90,220,255,255));
                    if (payload->IsDelivery()) state.gameplaySpawnDrop=GameplaySpawnDrop{gesture,*tile};
                }
            }
        }
        ImGui::EndDragDropTarget();
    }
    if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        if (hit) {
            state.gameplaySpawnSelection=hit;
            if (state.gameplaySpawnOwned)
                state.gameplaySpawnGesture=GameplaySpawnGesture{*hit,state.gameplaySpawnRevision,io.KeyCtrl};
        } else if (const auto tile=ground()) state.gameplaySpawnDestination=tile;
    }
    if (state.gameplaySpawnGesture) {
        const auto gesture=*state.gameplaySpawnGesture;
        if (!state.gameplaySpawnOwned || ImGui::IsKeyPressed(ImGuiKey_Escape)) state.gameplaySpawnGesture.reset();
        else if (ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
            if (const auto tile=ground(); tile && *tile!=gesture.from.tile &&
                    ImGui::GetMouseDragDelta(ImGuiMouseButton_Left).x*ImGui::GetMouseDragDelta(ImGuiMouseButton_Left).x+
                    ImGui::GetMouseDragDelta(ImGuiMouseButton_Left).y*ImGui::GetMouseDragDelta(ImGuiMouseButton_Left).y>16.f)
                state.gameplaySpawnDrop=GameplaySpawnDrop{gesture,*tile};
            state.gameplaySpawnGesture.reset();
        } else if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) state.gameplaySpawnGesture.reset();
        else if (const auto tile=ground()) {
            drawMapFootprint(map,projection,sourceLayer(tile->x-origin.x,tile->y-origin.y,tile->plane),
                tile->x-origin.x,tile->y-origin.y,1,1,IM_COL32(50,190,225,100),IM_COL32(90,220,255,255));
        }
    }
    draw->PopClipRect();
    if (!hovered) return;
    if (io.MouseWheel!=0) {
        state.mapDistance=std::clamp(state.mapDistance*std::pow(0.85f,io.MouseWheel),4.f,240.f);
        state.mapViewportDirty=true;
    }
    if (ImGui::IsMouseDown(ImGuiMouseButton_Right)) {
        state.mapYaw+=io.MouseDelta.x*.010f;
        state.mapPitch=std::clamp(state.mapPitch-io.MouseDelta.y*.010f,.12f,1.56f);
        state.mapViewportDirty=true;
    }
    if (ImGui::IsMouseDragging(ImGuiMouseButton_Middle)) {
        const float scale=2.f*state.mapDistance*std::tan(map.scene.camera.verticalFov*.5f)/std::max(1,state.viewportHeight);
        const float yaw=state.mapYaw+3.14159265f;
        state.activeMap->cameraOffset=map.cameraOffset+
            math::Vec3{std::cos(yaw),0,-std::sin(yaw)}*(-io.MouseDelta.x*scale)+
            math::Vec3{std::sin(yaw),0,std::cos(yaw)}*(io.MouseDelta.y*scale/std::max(.25f,std::sin(state.mapPitch)));
        state.mapViewportDirty=true;
    }
}

void renderMapInteraction(CacheExplorerState &state,
                          const ImVec2 &viewportSize) {
  ImGui::InvisibleButton("##MapViewportCanvas", viewportSize);

  auto& editor = state.worldEditor;
  auto& io = ImGui::GetIO();

  const bool hovered = ImGui::IsItemHovered();
  if (state.gameplaySpawnMode && state.studioWorldCanvas && state.activeMap) {
      renderGameplaySpawnInteraction(state,hovered);
      return;
  }
  const bool sculpting = editor.enabled && editor.draftOpen &&
      editor.tool != WorldEditorTool::Select &&
      state.activeMap && state.mapShowTerrain;


  editor.hoveredTile.reset();

  if (!io.WantTextInput && ImGui::IsKeyPressed(ImGuiKey_Escape, false) &&
      (state.objectDrag || state.paintStroke || editor.gesture.stroke())) {
    state.objectDrag.reset();
    state.paintStroke.reset();
    editor.gesture.cancel();
    editor.strokeRegion.reset();
    editor.status = "Gesture cancelled";
    return;
  }

  bool assetDragging = false;

  if (state.studioWorldCanvas && state.activeMap &&
      editor.draftOpen && ImGui::BeginDragDropTarget()) {

    if (const auto* payload = ImGui::AcceptDragDropPayload(
            "ELFORGE_LOCATION",
            ImGuiDragDropFlags_AcceptBeforeDelivery)) {

      if (payload->DataSize == sizeof(std::uint16_t)) {
        assetDragging = true;

        std::uint16_t asset;
        std::memcpy(&asset, payload->Data, sizeof(asset));

        const auto oldTile = state.selectedMapTile;
        const auto oldObject = state.selectedMapLocationOrdinal;

        pickMapElement(state, io.MousePos, false);
        editor.hoveredTile = state.selectedMapTile;

        state.selectedMapTile = oldTile;
        state.selectedMapLocationOrdinal = oldObject;

        if (payload->IsDelivery() && editor.hoveredTile) {
          state.worldClick = CacheExplorerState::WorldClick{
              state.activeMap->indexEntry.regionId,
              editor.generation,
              eld::studio::Tool::Place,
              editor.hoveredTile,
              std::nullopt,
              asset
          };
          state.worldClick->rotation = state.placementRotation;
          state.worldClick->shape = state.placementShape;
        }
      }
    }

    ImGui::EndDragDropTarget();
  }

  using StudioTool = eld::studio::Tool;

  const bool moving = state.studioWorldCanvas &&
      state.studioTool == StudioTool::Move &&
      state.activeMap && editor.draftOpen;

  if (!moving || (state.objectDrag &&
      (state.objectDrag->generation != editor.generation ||
       state.objectDrag->region !=
           state.activeMap->indexEntry.regionId))) {
    state.objectDrag.reset();
  }

  if (hovered && !assetDragging && state.studioWorldCanvas &&
      state.activeMap && editor.draftOpen &&
      (state.studioTool == StudioTool::Place ||
       state.studioTool == StudioTool::Paint ||
       moving)) {

    const auto previousTile = state.selectedMapTile;
    const auto previousObject = state.selectedMapLocationOrdinal;

    pickMapElement(state, io.MousePos, false);
    editor.hoveredTile = state.selectedMapTile;

    state.selectedMapTile = previousTile;
    state.selectedMapLocationOrdinal = previousObject;
  }

  if (state.objectDrag &&
      ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {

    if (hovered && editor.hoveredTile &&
        ([] {
          const auto delta = ImGui::GetMouseDragDelta(
              ImGuiMouseButton_Left);
          return delta.x * delta.x + delta.y * delta.y > 0.0f;
        }())) {
      auto action = *state.objectDrag;
      action.tile = editor.hoveredTile;
      state.worldClick = std::move(action);
    } else if (hovered) {
      // A click without motion still selects the placement for inspector tools.
      state.worldClick = std::move(state.objectDrag);
      state.worldClick->tool = StudioTool::Select;
    }

    state.objectDrag.reset();
  }

  if (state.studioWorldCanvas && state.activeMap && editor.draftOpen &&
      hovered && !assetDragging && !state.objectDrag && state.mapShowLocs &&
      !sculpting && state.studioTool != StudioTool::Place &&
      state.studioTool != StudioTool::Paint) {
    auto& map = *state.activeMap;
    const auto object = pickMapLocation(map, state.mapPlane,
        io.MousePos.x - state.viewportX, io.MousePos.y - state.viewportY);
    if (object) {
      const auto& location = map.region.location(*object);
      const auto projection = makeMapProjectionContext(state);
      drawMapFootprint(map, projection, location.sourcePlane,
          location.tile.x - map.worldBaseX(), location.tile.y - map.worldBaseY(),
          location.footprintWidth, location.footprintLength,
          IM_COL32(105,220,160,65), IM_COL32(130,245,180,255));
      char caption[180];
      std::snprintf(caption, sizeof(caption), "%s #%u  (%d, %d)  layer %u",
          location.definition ? location.definition->name.c_str() : "Location",
          unsigned(location.id), location.tile.x, location.tile.y,
          unsigned(location.sourcePlane));
      drawMapHint(io.MousePos, caption);
    }
  }

  if (state.activeMap && editor.hoveredTile &&
      (assetDragging || state.studioTool == StudioTool::Place || state.objectDrag)) {
    const auto& map = *state.activeMap;
    const auto tile = *editor.hoveredTile;
    const auto projection = makeMapProjectionContext(state);
    const auto center = map.tilePoint(tile.plane, {tile.x, tile.y});

    int width = state.previewWidth, length = state.previewLength;
    if (state.objectDrag && state.objectDrag->object &&
        *state.objectDrag->object < map.region.locations().size()) {
      const auto& location = map.region.location(*state.objectDrag->object);
      width = location.footprintWidth;
      length = location.footprintLength;
    }
    drawMapFootprint(map, projection, tile.plane, tile.x, tile.y, width, length,
        IM_COL32(105,220,160,65), IM_COL32(130,245,180,255));

    char caption[144];
    std::snprintf(caption, sizeof(caption), "%s  (%d, %d)  layer %zu",
        state.objectDrag ? (state.objectDrag->duplicate ? "Duplicate" : "Move")
            : state.previewAsset ? "Place  |  R to rotate" : "Choose a location",
        map.worldBaseX() + tile.x, map.worldBaseY() + tile.y, tile.plane);
    drawMapHint(io.MousePos, caption);

    if (!state.objectDrag) {
      auto* draw = ImGui::GetWindowDrawList();
      std::size_t triangles = 0;
      for (const auto& part : state.placementPreview) {
        auto transform = part.transform;
        transform.position = transform.position + center;
        const auto matrix =
            eld::render::buildModelMatrix(transform);

        for (const auto& mesh : part.model->meshes) {
          std::vector<MapProjectedPoint> projected;
          projected.reserve(mesh.vertices.size());

          for (const auto& vertex : mesh.vertices)
            projected.push_back(projectMapLocalPoint(
                projection,
                matrix.transformPoint(vertex.position)));

          for (std::size_t i = 0;
               i + 2 < mesh.indices.size() &&
               triangles < 12000; i += 3) {

            const auto a = mesh.indices[i];
            const auto b = mesh.indices[i + 1];
            const auto c = mesh.indices[i + 2];

            if (a >= projected.size() ||
                b >= projected.size() ||
                c >= projected.size())
              continue;

            const auto& pa = projected[a];
            const auto& pb = projected[b];
            const auto& pc = projected[c];

            if (!pa.valid || !pb.valid || !pc.valid)
              continue;

            draw->AddTriangle(
                pa.screen, pb.screen, pc.screen,
                IM_COL32(110,240,175,175), 1.0f);

            ++triangles;
          }
        }
      }
    }
  }

  if (assetDragging) {
    state.paintStroke.reset();
    return;
  }

  const bool painting =
      state.studioWorldCanvas &&
      state.studioTool == StudioTool::Paint &&
      state.activeMap && editor.draftOpen &&
      state.mapShowTerrain;

  if (!painting ||
      (state.paintStroke &&
       (state.paintStroke->generation != editor.generation ||
        state.paintStroke->region !=
            state.activeMap->indexEntry.regionId))) {
    state.paintStroke.reset();
  }

  if (painting) {
    const auto& map = *state.activeMap;
    const auto projection = makeMapProjectionContext(state);
    const auto origin = map.region.origin();
    const auto hover = editor.hoveredTile;
    if (hover && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
      state.paintStroke = SurfacePaintGesture{
          map.indexEntry.regionId, editor.generation, int(hover->plane),
          state.paintRadius, state.paintOperation, state.paintMaterial};
    }

    const bool released = ImGui::IsMouseReleased(ImGuiMouseButton_Left);
    const bool down = ImGui::IsMouseDown(ImGuiMouseButton_Left);
    if (state.paintStroke) {
      if (!hover) state.paintStroke->cursor.reset();
      else if (down || released)
        state.paintStroke->move({origin.x + hover->x, origin.y + hover->y,
                                 int(hover->plane)});
    }

    bool blocked = false;
    std::optional<std::uint16_t> missing;
    const auto preview = [&](int x, int y, int plane, bool accumulated) {
      const auto id = world::World::regionId(world::World::regionCoordAt({x, y, plane}));
      const bool allowed = id && (*id == map.indexEntry.regionId ||
          std::ranges::find(editor.editableRegions, *id) != editor.editableRegions.end());
      if (!allowed) {
        blocked = true;
        missing = id;
      }
      const ImU32 fill = !allowed ? IM_COL32(245,90,60,125) :
          accumulated ? IM_COL32(75,190,145,100) : IM_COL32(110,220,175,55);
      drawMapFootprint(map, projection, plane, x - origin.x, y - origin.y, 1, 1, fill,
          accumulated ? 0 : allowed ? IM_COL32(130,240,190,180) : IM_COL32(255,130,105,220));
    };

    if (state.paintStroke) {
      const auto& stroke = *state.paintStroke;
      for (const auto& tile : stroke.tiles)
        preview(tile.x, tile.y, stroke.sourcePlane, true);
    }
    if (hover) {
      const int x = origin.x + hover->x, y = origin.y + hover->y;
      const bool otherLayer = state.paintStroke &&
          state.paintStroke->sourcePlane != int(hover->plane);
      if (!otherLayer)
        SurfacePaintGesture::footprint(x, y,
            state.paintStroke ? state.paintStroke->radius : state.paintRadius,
            [&](int tx, int ty) { preview(tx, ty, int(hover->plane), false); });
      char caption[144];
      std::snprintf(caption, sizeof(caption), "(%d, %d)  layer %zu  |  %zu tiles",
          x, y, hover->plane, state.paintStroke ? state.paintStroke->tiles.size() : 0);
      const auto notice = missing
          ? "Add region " + std::to_string(*missing) + " to the draft"
          : blocked ? "Outside world bounds"
          : otherLayer ? "Return to the stroke's source layer" : std::string(caption);
      drawMapHint(io.MousePos, notice.c_str(), blocked || otherLayer);
    }

    if (state.paintStroke) {
      if (released && blocked) {
        editor.status = "Stroke cancelled. Include every touched region in the draft.";
      } else if (released && !state.paintStroke->tiles.empty()) {
        const auto& stroke = *state.paintStroke;
        state.worldClick = CacheExplorerState::WorldClick{
            stroke.region, stroke.generation, StudioTool::Paint, std::nullopt, std::nullopt};
        state.worldClick->paint = std::move(state.paintStroke);
      }
      if (released || !down) state.paintStroke.reset();
      return;
    }
  }

  if (!sculpting) {
    editor.gesture.cancel();
    editor.strokeRegion.reset();
  }

  if (sculpting) {
    const auto regionId = state.activeMap->indexEntry.regionId;

    if (editor.gesture.stroke() &&
        (editor.strokeRegion != regionId ||
         editor.gesture.stroke()->generation != editor.generation)) {
      editor.gesture.cancel();
    }

    if (hovered) {
      // Terrain tools ignore object picking.
      const auto previousTile = state.selectedMapTile;
      const auto previousObject = state.selectedMapLocationOrdinal;
      pickMapElement(state, io.MousePos, false);
      editor.hoveredTile = state.selectedMapTile;

      state.selectedMapTile = previousTile;
      state.selectedMapLocationOrdinal = previousObject;

      if (editor.hoveredTile) {
        const auto tile = *editor.hoveredTile;
        const auto origin = state.activeMap->region.origin();

        const forge::TerrainDab point{
            origin.x + tile.x + 0.5,
            origin.y + tile.y + 0.5
        };

        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
          auto brush = editor.brush;

          switch (editor.tool) {
          case WorldEditorTool::Raise:
            brush.operation = forge::TerrainBrushOperation::Raise;
            break;
          case WorldEditorTool::Lower:
            brush.operation = forge::TerrainBrushOperation::Lower;
            break;
          case WorldEditorTool::Flatten:
            brush.operation = forge::TerrainBrushOperation::Flatten;
            break;
          case WorldEditorTool::Smooth:
            brush.operation = forge::TerrainBrushOperation::Smooth;
            break;
          default:
            break;
          }

          editor.gesture.begin(
              editor.generation,
              static_cast<int>(tile.plane),
              brush, point);

          editor.strokeRegion = regionId;
        }

        if (editor.gesture.stroke() &&
            editor.gesture.stroke()->sourcePlane != int(tile.plane)) {
          editor.gesture.suspend();
        } else {
          editor.gesture.move(point);
        }

        char caption[120];
        std::snprintf(caption, sizeof(caption), "(%d, %d)  layer %zu",
            origin.x + tile.x, origin.y + tile.y, tile.plane);
        drawMapHint(io.MousePos, caption);

        const auto projection = makeMapProjectionContext(state);

        const auto center = projectMapLocalPoint(
            projection,
            state.activeMap->tilePoint(tile.plane, {tile.x, tile.y}));

        if (center.valid) {
          const float radius = static_cast<float>(editor.brush.radius);

          auto* draw = ImGui::GetWindowDrawList();

          draw->PushClipRect(
              ImGui::GetItemRectMin(),
              ImGui::GetItemRectMax(), true);

          constexpr int segments = 48;

          for (int i = 0; i < segments; ++i) {
            const auto project = [&](int index) {
              const float angle = index * 6.28318530718f / segments;

              auto position = state.activeMap->tilePoint(
                  tile.plane, {tile.x, tile.y});

              position.x += std::cos(angle) * radius;
              position.z += std::sin(angle) * radius;

              return projectMapLocalPoint(projection, position);
            };

            const auto a = project(i);
            const auto b = project(i + 1);

            if (a.valid && b.valid) {
              draw->AddLine(a.screen, b.screen,
                  IM_COL32(225, 240, 170, 255), 2.0f);
            }
          }

          draw->PopClipRect();
        }
      } else {
        editor.gesture.suspend();
      }
    } else {
      editor.gesture.suspend();
    }

    if (editor.gesture.stroke() &&
        !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
      if (ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
        editor.pendingStroke = *editor.gesture.stroke();
      }

      editor.gesture.cancel();
      editor.strokeRegion.reset();
    }
  }

  if (!hovered) return;

  if (editor.enabled && !io.WantTextInput && io.KeyCtrl) {
    if (ImGui::IsKeyPressed(ImGuiKey_Z, false)) {
      if (io.KeyShift) editor.redoRequested = true;
      else editor.undoRequested = true;
    }
  }

  if (editor.gesture.stroke()) return;

  if ((state.studioWorldCanvas || state.readOnlyViewer) &&
      state.activeMap) {
    auto& map = *state.activeMap;

    if (!state.objectDrag &&
        ImGui::IsMouseDragging(ImGuiMouseButton_Middle)) {

      const float units =
          2.0f * state.mapDistance *
          std::tan(map.scene.camera.verticalFov * 0.5f) /
          std::max(1, state.viewportHeight);

      const float yaw = state.mapYaw + 3.14159265f;

      const eld::math::Vec3 right{
          std::cos(yaw), 0.0f, -std::sin(yaw)
      };

      const eld::math::Vec3 forward{
          std::sin(yaw), 0.0f, std::cos(yaw)
      };

      map.cameraOffset =
          map.cameraOffset +
          right * (-io.MouseDelta.x * units) +
          forward * (io.MouseDelta.y * units /
                     std::max(0.25f, std::sin(state.mapPitch)));

      state.mapViewportDirty = true;
    }

    if (!io.WantTextInput && !ImGui::IsAnyItemActive()) {
      if (ImGui::IsKeyPressed(ImGuiKey_Home, false)) {
        map.cameraOffset = {};
        state.mapYaw = 0.75f;
        state.mapPitch = 0.62f;
        state.mapDistance = 82.0f;
        state.mapViewportDirty = true;
      }

      if (ImGui::IsKeyPressed(ImGuiKey_Keypad7, false)) {
        state.mapYaw = 0.0f;
        state.mapPitch = 1.56f;
        state.mapViewportDirty = true;
      }

      if (ImGui::IsKeyPressed(ImGuiKey_F, false)) {
        std::optional<eld::math::Vec3> focus;

        if (state.selectedMapLocationOrdinal &&
            *state.selectedMapLocationOrdinal <
                map.region.locations().size()) {

          focus = map.locationPoint(map.region.location(
              *state.selectedMapLocationOrdinal));

        } else if (state.selectedMapTile) {
          const auto tile = *state.selectedMapTile;

          focus = map.tilePoint(
              tile.plane, {tile.x, tile.y});
        }

        if (focus) {
          map.cameraOffset = *focus;
          map.cameraOffset.y -=
              map.averagePlaneHeights[state.mapPlane];

          state.mapDistance = 12.0f;
          state.mapViewportDirty = true;
        }
      }

      if (state.studioWorldCanvas &&
          !state.readOnlyViewer &&
          editor.draftOpen &&
          state.selectedMapLocationOrdinal &&
          ImGui::IsKeyPressed(ImGuiKey_Delete, false)) {

        state.worldClick = CacheExplorerState::WorldClick{
            map.indexEntry.regionId,
            editor.generation,
            StudioTool::Erase,
            std::nullopt,
            state.selectedMapLocationOrdinal
        };
      }
    }
  }

  if (io.MouseWheel != 0.0f) {
    state.mapDistance =
        std::clamp(state.mapDistance *
                    std::pow(0.85f, io.MouseWheel),
                    4.0f, 240.0f);
    state.mapViewportDirty = true;
  }

  if (state.studioWorldCanvas &&
      state.activeMap && editor.draftOpen &&
      state.selectedMapLocationOrdinal &&
      !state.objectDrag &&
      (state.studioTool == StudioTool::Move ||
       state.studioTool == StudioTool::Rotate)) {

    auto& map = *state.activeMap;
    const auto ordinal = *state.selectedMapLocationOrdinal;

    if (ordinal < map.region.locations().size()) {
      const auto location = map.region.location(ordinal);
      const auto center = map.locationPoint(location);
      const auto projection = makeMapProjectionContext(state);
      const auto pivot =
          projectMapLocalPoint(projection, center);

      auto* draw = ImGui::GetWindowDrawList();

      if (pivot.valid) {
        const float length = std::clamp(
            state.mapDistance * 0.065f, 0.8f, 12.0f);

        if (state.studioTool == StudioTool::Move) {
          constexpr int directions[4][2] = {
              {1,0}, {-1,0}, {0,1}, {0,-1}
          };

          for (const auto& direction : directions) {
            auto endpoint = center;
            endpoint.x += direction[0] * length;
            endpoint.z += direction[1] * length;

            const auto point =
                projectMapLocalPoint(projection, endpoint);

            if (!point.valid)
              continue;

            const bool hot =
                mapScreenDistanceSquared(
                    io.MousePos, point.screen) < 100.0f;

            const auto color = hot
                ? IM_COL32(255,230,100,255)
                : direction[0]
                  ? IM_COL32(235,95,95,255)
                  : IM_COL32(95,165,245,255);

            draw->AddLine(
                pivot.screen, point.screen, color, 3.0f);

            draw->AddCircleFilled(
                point.screen, hot ? 7.0f : 5.0f, color);

            if (hot && ImGui::IsMouseClicked(
                           ImGuiMouseButton_Left)) {

              const auto origin = map.region.origin();

              const int x = int(location.tile.x) -
                  origin.x + direction[0];

              const int y = int(location.tile.y) -
                  origin.y + direction[1];

              const auto owner = world::World::regionId(world::World::regionCoordAt(
                  {origin.x + x, origin.y + y, location.sourcePlane}));
              if (owner && (*owner == map.indexEntry.regionId ||
                  std::ranges::find(editor.editableRegions, *owner) != editor.editableRegions.end())) {

                state.worldClick =
                    CacheExplorerState::WorldClick{
                        map.indexEntry.regionId,
                        editor.generation,
                        StudioTool::Move,
                        MapTileSelection{location.sourcePlane,x,y},
                        ordinal
                    };
              } else {
                editor.status = "Include the destination region in the draft";
              }

              return;
            }
          }
        } else {
          constexpr float radius = 42.0f;

          const float distance = std::sqrt(
              mapScreenDistanceSquared(
                  io.MousePos, pivot.screen));

          const bool hot =
              std::abs(distance - radius) < 9.0f;

          draw->AddCircle(
              pivot.screen, radius,
              hot ? IM_COL32(255,230,100,255)
                  : IM_COL32(110,220,145,255),
              48, 3.0f);

          draw->AddText(
              ImVec2(pivot.screen.x + radius + 5,
                     pivot.screen.y),
              IM_COL32(220,240,225,255),
              "90 deg");

          if (hot && ImGui::IsMouseClicked(
                         ImGuiMouseButton_Left)) {

            state.worldClick =
                CacheExplorerState::WorldClick{
                    map.indexEntry.regionId,
                    editor.generation,
                    StudioTool::Rotate,
                    std::nullopt,
                    ordinal
                };

            return;
          }
        }
      }
    }
  }

  if (!sculpting && !painting && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
    using eld::studio::Tool;

    const bool terrainOnly = state.studioWorldCanvas &&
        (state.studioTool == Tool::Place ||
         state.studioTool == Tool::Paint);

    pickMapElement(state, io.MousePos, !terrainOnly);

    if (state.studioWorldCanvas &&
        state.activeMap && editor.draftOpen) {
      state.worldClick = CacheExplorerState::WorldClick{
          state.activeMap->indexEntry.regionId,
          editor.generation,
          state.studioTool,
          state.selectedMapTile,
          state.selectedMapLocationOrdinal
      };

      state.worldClick->rotation = state.placementRotation;
      state.worldClick->shape = state.placementShape;
      state.worldClick->asset = state.previewAsset;

      if (moving && state.selectedMapLocationOrdinal) {
        state.objectDrag = state.worldClick;
        state.objectDrag->duplicate = io.KeyCtrl;
        state.worldClick.reset();
      }
    }
  }

  if (ImGui::IsMouseDown(ImGuiMouseButton_Right)) {
    state.mapYaw += io.MouseDelta.x * 0.010f;
    state.mapPitch =
        std::clamp(state.mapPitch - io.MouseDelta.y * 0.010f,
                   0.12f, 1.56f);
    state.mapViewportDirty = true;
  }
}

} // namespace

void ViewportPanel::shutdown() {
  npcPreview_ = {};
  viewportSurface_.shutdown();
  viewportRenderer_ = nullptr;

  glViewportSurface_.shutdown();
}

namespace {

bool isNpcPreview(const CacheExplorerState& state) {
  return state.readOnlyViewer && state.selection.type == CacheTreeNodeType::Npc &&
      state.activeNpc && state.activeModel && state.activeRenderModel;
}

// Include presentation effects in the picking scene. An effect in front of
// the NPC occludes it and cannot be confused with a native model reference.
void addPresentationObjects(eld::render::RenderScene& scene, const CacheExplorerState& state) {
  for (const auto& extra : state.presentationObjects)
    scene.objects.push_back({.model=extra.model,.transform=extra.transform});
}

std::optional<eld::graphics::NpcSurface> pickNpcSurface(
    const CacheExplorerState& state, float x, float y) {
  eld::render::RenderScene scene;
  scene.camera = state.camera;
  scene.camera.viewportWidth = state.viewportWidth;
  scene.camera.viewportHeight = state.viewportHeight;
  scene.objects.push_back({.model=state.activeRenderModel,.transform=state.modelTransform,.pose=state.activePose});
  addPresentationObjects(scene,state);
  const auto hit = eld::render::ScenePicker{}.pick(scene,std::floor(x)+.5f,std::floor(y)+.5f,
      eld::render::PickingProjection::SoftwarePreview);
  if (!hit) return std::nullopt;
  return eld::graphics::npcSurface(*state.activeModel,scene,*hit);
}

void showNpcSurface(const CacheExplorerState& state, const eld::graphics::NpcSurface& hit,
                    bool currentFrame) {
  ImGui::BeginTooltip();
  const auto alias = state.npcModelLabel ? state.npcModelLabel(hit.modelId) : std::string{};
  if (!alias.empty()) ImGui::TextUnformatted(alias.c_str());
  ImGui::Text("%s %u · Model #%u",hit.dialogueHead ? "Dialogue head" : "Body slot",
      unsigned(hit.slot)+1,unsigned(hit.modelId));
  ImGui::TextDisabled("Mesh %zu · Face %u",hit.meshIndex,unsigned(hit.faceIndex));
  if (hit.textureId) ImGui::Text("Texture #%u",unsigned(*hit.textureId));
  else if (hit.color != hit.originalColor)
    ImGui::Text("Color %u → %u",unsigned(hit.originalColor),unsigned(hit.color));
  else ImGui::Text("Color %u",unsigned(hit.color));
  if (state.explorerGeometryAvailable) {
    if (!currentFrame) ImGui::TextDisabled("Preview changed. Select again.");
    else ImGui::TextDisabled("Click for editing options");
  }
  ImGui::EndTooltip();
}

bool isModelWorkspace(ViewportViewKind kind) {
  switch (kind) {
  case ViewportViewKind::Animation:
  case ViewportViewKind::Npc:
  case ViewportViewKind::Location:
  case ViewportViewKind::SpotAnimation:
  case ViewportViewKind::Model:
    return true;

  case ViewportViewKind::None:
  case ViewportViewKind::Map:
  case ViewportViewKind::Midi:
  case ViewportViewKind::Interface:
  case ViewportViewKind::Texture:
  case ViewportViewKind::Image:
  case ViewportViewKind::Sprite:
    return false;
  }

  return false;
}

bool isDockedWorkspace(ViewportViewKind kind) {
  switch (kind) {
  case ViewportViewKind::Midi:
  case ViewportViewKind::Interface:
  case ViewportViewKind::Texture:
  case ViewportViewKind::Image:
  case ViewportViewKind::Sprite:
    return true;

  case ViewportViewKind::None:
  case ViewportViewKind::Map:
  case ViewportViewKind::Animation:
  case ViewportViewKind::Npc:
  case ViewportViewKind::Location:
  case ViewportViewKind::SpotAnimation:
  case ViewportViewKind::Model:
    return false;
  }

  return false;
}

std::string selectedNumericId(const CacheExplorerState &state) {
  if (state.selection.definitionId >= 0) {
    return std::to_string(state.selection.definitionId);
  }

  if (state.selection.fileId >= 0) {
    return std::to_string(state.selection.fileId);
  }

  if (state.selection.regionId >= 0) {
    return std::to_string(state.selection.regionId);
  }

  return {};
}

std::string workspaceIdentity(const CacheExplorerState &state,
                              ViewportViewKind kind) {
  const std::string id = selectedNumericId(state);

  const auto withId = [&id](const char *label) {
    return id.empty() ? std::string(label) : std::string(label) + " " + id;
  };

  switch (kind) {
  case ViewportViewKind::Map:
    if (state.activeMap.has_value()) {
      return "MAP " + std::to_string(state.activeMap->indexEntry.regionId);
    }

    return withId("MAP");

  case ViewportViewKind::Midi:
    return withId("MIDI");

  case ViewportViewKind::Interface:
    return withId("INTERFACE");

  case ViewportViewKind::Npc:
    return withId("NPC");

  case ViewportViewKind::Location:
    return withId("OBJECT");

  case ViewportViewKind::SpotAnimation:
    return withId("SPOT ANIMATION");

  case ViewportViewKind::Model:
    return withId("MODEL");

  case ViewportViewKind::Texture:
    return withId("TEXTURE");

  case ViewportViewKind::Image:
    return state.selection.name.empty()
               ? std::string("IMAGE")
               : std::string("IMAGE ") + state.selection.name;

  case ViewportViewKind::Sprite:
    if (!state.selection.name.empty()) {
      return std::string("SPRITE ") + state.selection.name;
    }

    return withId("SPRITE");

  case ViewportViewKind::Animation:
    if (state.activeAnimation.has_value()) {
      return "ANIMATION " + std::to_string(state.activeAnimation->fileId);
    }

    return withId("ANIMATION");

  case ViewportViewKind::None:
  default:
    return "VIEW";
  }
}

std::string workspaceSummary(const CacheExplorerState &state,
                             ViewportViewKind kind) {
  switch (kind) {
  case ViewportViewKind::Map:
    if (state.activeMap.has_value()) {
      return std::to_string(state.activeMap->indexEntry.regionX()) + ", " +
             std::to_string(state.activeMap->indexEntry.regionY()) + "  ·  " +
             std::to_string(state.activeMap->stats.locPlacements) + " objects";
    }
    break;

  case ViewportViewKind::Midi:
    return state.midiView.totalTicks > 0
               ? std::to_string(state.midiView.totalTicks) + " ticks"
               : state.midiView.playbackStatus;

  case ViewportViewKind::Interface:
    return state.selection.label;

  case ViewportViewKind::Npc:
  case ViewportViewKind::Location:
  case ViewportViewKind::SpotAnimation:
  case ViewportViewKind::Model:
    if (state.activeModel.has_value()) {
      return std::to_string(state.activeModel->vertices.size()) +
             " vertices  ·  " +
             std::to_string(state.activeModel->faces.size()) + " faces";
    }
    break;

  case ViewportViewKind::Texture:
    if (static_cast<bool>(state.activeTexture)) {
      return std::to_string(state.activeTexture->width) + " x " +
             std::to_string(state.activeTexture->height);
    }
    break;

  case ViewportViewKind::Image:
    if (state.activeImage.has_value()) {
      return std::to_string(state.activeImage->width) + " x " +
             std::to_string(state.activeImage->height);
    }
    break;

  case ViewportViewKind::Sprite:
    if (state.activeSpritePreview) {
      return std::to_string(state.activeSpritePreview->width) + " x " +
             std::to_string(state.activeSpritePreview->height) + "  ·  frame " +
             std::to_string(state.displayedSpriteFrame.value_or(std::max(state.selection.frameId, 0)));
    }
    break;

  case ViewportViewKind::Animation:
    if (state.activeAnimation.has_value()) {
      return std::to_string(state.activeAnimation->animation->frames.size()) +
             " frames  ·  " +
             std::to_string(state.activeAnimation->animation->skeleton.slots.size()) +
             " slots";
    }
    break;

  case ViewportViewKind::None:
    break;
  }

  return {};
}

void renderWorkspaceHeader(const CacheExplorerState &state,
                           ViewportViewKind kind) {
  ui::workspace::renderIdentityHeader(workspaceIdentity(state, kind),
                                      workspaceSummary(state, kind));
}

void renderImageWorkspace(CacheExplorerState &state, ViewportViewKind kind,
                          const ImVec2 &controlsPosition,
                          const ImVec2 &controlsSize) {
  const bool sprite = kind == ViewportViewKind::Sprite;

  const std::uint32_t width =
      sprite ? (state.activeSpritePreview ? state.activeSpritePreview->width
                                               : 0)
             : (state.activeImage.has_value() ? state.activeImage->width : 0);

  const std::uint32_t height =
      sprite
          ? (state.activeSpritePreview ? state.activeSpritePreview->height
                                            : 0)
          : (state.activeImage.has_value() ? state.activeImage->height : 0);

  const viewport_workspace::BottomRow layout =
      viewport_workspace::bottomRow(controlsSize.x);

  ui::workspace::beginDockedHud(sprite ? "##SpriteBottomHud"
                                       : "##ImageBottomHud",
                                controlsPosition, controlsSize);

  const float cardY =
      ui::workspace::dockedCardY(controlsPosition, controlsSize);

  ui::workspace::beginCard(
      sprite ? "##SpriteViewCard" : "##ImageViewCard",
      ImVec2(controlsPosition.x + layout.leftX, cardY),
      ImVec2(viewport_workspace::LeftWidth, viewport_workspace::CardHeight));

  ui::workspace::centeredText("VIEW", 7.0f, true);

  if (state.imageCanvas) {
    char value[32];
    std::snprintf(value,sizeof(value),"%.1fx",double(state.imageCanvas->scale));
    ui::workspace::centeredText(value,34.0f);
  } else ui::workspace::centeredText("FIT",34.0f);

  ui::workspace::centeredText("native pixels", 61.0f, true);

  ui::workspace::endCard();

  if (layout.centerWidth >= 150.0f) {
    ui::workspace::beginCard(
        sprite ? "##SpriteInfoCard" : "##ImageInfoCard",
        ImVec2(controlsPosition.x + layout.centerX, cardY),
        ImVec2(layout.centerWidth, viewport_workspace::CardHeight));

    ui::workspace::centeredText(sprite ? "SPRITE" : "IMAGE", 7.0f, true);

    ui::workspace::centeredText(
        std::to_string(width) + " x " + std::to_string(height), 34.0f);

    if (sprite) {
      ui::workspace::centeredText(
          "frame " + std::to_string(state.displayedSpriteFrame.value_or(std::max(state.selection.frameId, 0))),
          61.0f, true);
    }

    ui::workspace::endCard();
  }

  ui::workspace::beginCard(
      sprite ? "##SpriteSourceCard" : "##ImageSourceCard",
      ImVec2(controlsPosition.x + layout.rightX, cardY),
      ImVec2(layout.rightWidth, viewport_workspace::CardHeight));

  ui::workspace::centeredText("SOURCE", 7.0f, true);

  std::string source = state.selection.label;

  if (source.empty()) {
    source = state.selection.name;
  }

  if (source.empty()) {
    source = "cache asset";
  }

  if (source.size() > 38) {
    source = source.substr(0, 35) + "...";
  }

  ui::workspace::centeredText(source, 34.0f);

  std::string sourceIds = "archive " +
                          std::to_string(state.selection.archiveId) +
                          "  ·  file " + std::to_string(state.selection.fileId);

  if (sprite) {
    sourceIds +=
        "  ·  frame " + std::to_string(std::max(state.selection.frameId, 0));
  }

  ui::workspace::centeredText(state.selection.fileId<0 ? "Project draft" : sourceIds, 61.0f, true);

  ui::workspace::endCard();

  ui::workspace::endDockedHud();
}

} // namespace

void ViewportPanel::render(
    CacheExplorerState &state, float width, float height,
    eld::audio::MidiPlayer &midiPlayer,
    const std::function<void()> &renderAnimationControls) {
  ImGui::BeginChild("ViewportPanel", ImVec2(width, height), true);

  const ImVec2 available = ImGui::GetContentRegionAvail();

  const ViewportViewKind viewKind = workspaceRouter_.kindFor(state);

  workspaceRouter_.update(state, viewKind);

  midiView_.update(state.activeMidi.get(), state.selection.fileId,
                   state.midiView);

  const bool workspaceActive = viewKind != ViewportViewKind::None;

  const bool modelWorkspace = isModelWorkspace(viewKind);

  const bool dockedWorkspace = isDockedWorkspace(viewKind);

  const bool immersiveWorkspace =
      modelWorkspace || viewKind == ViewportViewKind::Map;

  const float spacing = ImGui::GetStyle().ItemSpacing.y;

  const bool showHeader =
      workspaceActive &&
      !(state.compactWorldCanvas &&
        viewKind == ViewportViewKind::Map);

  const float headerHeight =
      showHeader ? ui::workspace::HeaderHeight + spacing : 0.0f;

  const bool showModelToolbar = modelWorkspace && state.activeRenderModel;
  const float toolbarHeight = showModelToolbar
      ? ModelViewPanel::toolbarHeight(available.x) + ModelViewPanel::displayToolbarHeight(available.x) + 2.f*spacing : 0.f;
  const float bodyHeight = std::max(available.y - headerHeight - toolbarHeight, 1.0f);

  // --------------------------------------------------------
  // SHARED IDENTITY HEADER
  // --------------------------------------------------------

  if (showHeader) {
    ImGui::BeginChild("##ViewportWorkspaceHeader",
                      ImVec2(0.0f, ui::workspace::HeaderHeight), false,
                      ImGuiWindowFlags_NoScrollbar |
                          ImGuiWindowFlags_NoScrollWithMouse);

    renderWorkspaceHeader(state, viewKind);

    if (state.readOnlyViewer && explorerHeaderAction) {
      // Reserve the rightmost portion of the header
      // for the compact alias action.
      ImGui::SameLine();
      const float remaining = ImGui::GetContentRegionAvail().x;

      if (remaining >= 65.f) {
        if (remaining > 100.f)
          ImGui::SetCursorPosX(
              ImGui::GetCursorPosX()+remaining-100.f);

        explorerHeaderAction();
      }
    }

    ImGui::EndChild();
  }

  // --------------------------------------------------------
  // One dedicated horizontal toolbar, outside the canvas. This prevents
  // clicking a viewport control from also interacting with the model.
  if (showModelToolbar)
    workspaceRouter_.renderModelToolbar(state);

  // WORKSPACE COMPOSITION
  //
  // 3D / map:
  //   canvas fills the remaining body.
  //
  // 2D / MIDI:
  //   canvas is display-faithful and stops BEFORE controls.
  //   controls live in a real dock underneath it.
  // --------------------------------------------------------

  constexpr float MinimumCanvasHeight = 80.0f;

  const float dockHeight =
      dockedWorkspace
          ? std::min(ui::workspace::DockHeight,
                     std::max(bodyHeight - MinimumCanvasHeight - spacing, 0.0f))
          : 0.0f;

  const float canvasHeight = std::max(
      bodyHeight - (dockHeight > 0.0f ? dockHeight + spacing : 0.0f), 1.0f);

  if (workspaceActive) {
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
  }

  ImGui::BeginChild("ViewportCanvasWindow", ImVec2(0.0f, canvasHeight),
                    dockedWorkspace || !workspaceActive,
                    ImGuiWindowFlags_NoScrollbar |
                        ImGuiWindowFlags_NoScrollWithMouse);

  if (workspaceActive) {
    ImGui::PopStyleVar();
  }

  const ImVec2 viewportPosition = ImGui::GetCursorScreenPos();

  const ImVec2 viewportSize = ImGui::GetContentRegionAvail();

  // state.viewport* always means the TRUE render canvas.
  // It never includes a 2D control dock.
  state.viewportX = static_cast<int>(viewportPosition.x);

  state.viewportY = static_cast<int>(viewportPosition.y);

  state.viewportWidth = std::max(static_cast<int>(viewportSize.x), 1);

  state.viewportHeight = std::max(static_cast<int>(viewportSize.y), 1);

  if (viewportRenderer_ != nullptr) {
    viewportSurface_.ensure(viewportRenderer_, state.viewportWidth,
                            state.viewportHeight);
  }

  // --------------------------------------------------------
  // BASE CANVAS
  // --------------------------------------------------------

  if (viewKind != ViewportViewKind::Midi &&
      viewportSurface_.texture() != nullptr) {
    const ImVec2 viewportEnd{viewportPosition.x + viewportSize.x,
                             viewportPosition.y + viewportSize.y};

    ImGui::GetWindowDrawList()->AddImage(
        (ImTextureID)(std::intptr_t)viewportSurface_.texture(),
        viewportPosition, viewportEnd);
  }

  if (viewKind == ViewportViewKind::Midi) {
    midiViewPanel_.renderVisualization(state.midiView, midiPlayer,
                                       viewportSize);
  }

  // The soft light/vignette is presentation for 3D scenes.
  // Never tint a texture, sprite, image, interface, or MIDI
  // visualization while somebody is inspecting its pixels.
  if (immersiveWorkspace && !state.studioWorldCanvas && !state.readOnlyViewer) {
    ui::workspace::drawViewportAtmosphere(ImGui::GetWindowDrawList(),
                                          viewportPosition, viewportSize);
  }

  // --------------------------------------------------------
  // VIEWPORT INTERACTION
  // --------------------------------------------------------

  const auto previousSurface = std::exchange(state.npcHoveredSurface,std::nullopt);
  state.npcHoverChanged = false;
  if (viewKind == ViewportViewKind::Map) {
    ImGui::SetCursorScreenPos(viewportPosition);

    renderMapInteraction(state, viewportSize);
  } else if (modelWorkspace) {
    const bool shared = !state.readOnlyViewer && state.activeRenderModel &&
        state.selection.key.starts_with("forge/shared-model/");
    if (shared && ImGui::IsWindowHovered() && !ImGui::GetIO().WantTextInput &&
        !ImGui::IsAnyItemActive() && !ImGui::IsMouseDown(ImGuiMouseButton_Right)) {
      if (ImGui::IsKeyPressed(ImGuiKey_W)) state.viewportGizmoMode = ViewportGizmoMode::Move;
      if (ImGui::IsKeyPressed(ImGuiKey_E)) state.viewportGizmoMode = ViewportGizmoMode::Rotate;
      if (ImGui::IsKeyPressed(ImGuiKey_R)) state.viewportGizmoMode = ViewportGizmoMode::Scale;
      if (ImGui::IsKeyPressed(ImGuiKey_F)) {
        bool found = false;
        for (const auto& mesh : state.activeRenderModel->meshes) {
          if (!state.studioSelectedMesh || mesh.sourceMeshId != state.studioSelectedMesh || !mesh.bounds) continue;
          state.viewportCameraPivot = (mesh.bounds->minimum+mesh.bounds->maximum)*.5f;
          state.viewportCameraDistance = std::max(8.f,(mesh.bounds->maximum-mesh.bounds->minimum).length()*2.f);
          updateEditorCameraPosition(state);
          found = true; break;
        }
        if (!found) viewer::focusAsset(state);
      }
    }
    const bool npcScaleAvailable = state.readOnlyViewer && state.npcScaleTarget &&
        state.npcScaleTarget->key == state.selection.key;
    if (npcScaleAvailable && ImGui::IsWindowHovered() && !ImGui::GetIO().WantTextInput &&
        !ImGui::IsAnyItemActive() && !ImGui::IsMouseDown(ImGuiMouseButton_Right) &&
        ImGui::IsKeyPressed(ImGuiKey_R))
      { state.npcScaleTool = true; state.viewerColorPick = false; }
    const bool boxMode = shared && state.studioElementMode && state.studioBoxSelect;
    bool overHandle = false;
    const bool moving = !boxMode && sharedMoveGizmo(state, viewportPosition, viewportSize, overHandle);
    struct BoxDrag { ImVec2 start; std::string key; std::uint64_t revision; std::uint32_t mesh; int kind; };
    static std::optional<BoxDrag> box;
    const auto cursor = ImGui::GetIO().MousePos;
    const bool inside = cursor.x>=viewportPosition.x && cursor.y>=viewportPosition.y &&
        cursor.x<viewportPosition.x+viewportSize.x && cursor.y<viewportPosition.y+viewportSize.y;
    if (box && (!boxMode || !state.studioSelectedMesh || box->mesh!=*state.studioSelectedMesh ||
        box->key!=state.selection.key || box->revision!=state.studioModelRevision ||
        box->kind!=state.studioElementKind || ImGui::IsKeyPressed(ImGuiKey_Escape))) box.reset();
    if (boxMode && state.studioSelectedMesh && inside && ImGui::IsWindowHovered() &&
        !ImGui::IsAnyItemActive() && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
      box=BoxDrag{cursor,state.selection.key,state.studioModelRevision,*state.studioSelectedMesh,state.studioElementKind};
    if (box) {
      const ImVec2 end{std::clamp(cursor.x,viewportPosition.x,viewportPosition.x+viewportSize.x),
                       std::clamp(cursor.y,viewportPosition.y,viewportPosition.y+viewportSize.y)};
      const ImVec2 a{std::min(box->start.x,end.x),std::min(box->start.y,end.y)};
      const ImVec2 b{std::max(box->start.x,end.x),std::max(box->start.y,end.y)};
      auto* draw=ImGui::GetWindowDrawList();
      draw->AddRectFilled(a,b,IM_COL32(70,210,190,35));
      draw->AddRect(a,b,IM_COL32(70,210,190,230));
      if (ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
        auto& ids=state.studioElements;
        if (!ImGui::GetIO().KeyShift && !ImGui::GetIO().KeyCtrl) ids.clear();
        const auto add=[&](std::uint32_t id) {
          if (std::find(ids.begin(),ids.end(),id)==ids.end()) ids.push_back(id);
        };
        const auto matrix=eld::render::buildModelMatrix(state.modelTransform);
        const auto contains=[&](const auto& p) {
          return p.valid && p.screen.x>=a.x && p.screen.x<=b.x && p.screen.y>=a.y && p.screen.y<=b.y;
        };
        for (const auto& mesh:state.activeRenderModel->meshes) {
          if (mesh.sourceMeshId!=state.studioSelectedMesh || mesh.sourceVertexIds.size()!=mesh.vertices.size()) continue;
          std::map<std::uint32_t,bool> points;
          for (std::size_t i=0;i<mesh.vertices.size();++i) {
            const auto p=projectWorld(state,viewportPosition,matrix.transformPoint(mesh.vertices[i].position));
            points[mesh.sourceVertexIds[i]]=contains(p);
            if (box->kind==0 && contains(p)) add(mesh.sourceVertexIds[i]);
          }
          if (box->kind==1) for (const auto& edge:mesh.sourceEdges)
            if (points[edge.a] && points[edge.b]) add(edge.id);
          if (box->kind==2) {
            std::map<std::uint32_t,bool> faces;
            for (std::size_t i=0;i<mesh.sourceFaceIds.size() && i*3+2<mesh.indices.size();++i) {
              const auto id=mesh.sourceFaceIds[i];
              auto [it,inserted]=faces.emplace(id,true);
              for (int j=0;j<3;++j) {
                const auto index=mesh.indices[i*3+j];
                if (index>=mesh.sourceVertexIds.size() || !points[mesh.sourceVertexIds[index]]) it->second=false;
              }
            }
            for (const auto& [id,contained]:faces) if (contained) add(id);
          }
        }
        state.studioElementRevision=state.studioModelRevision;
        box.reset();
      }
    }
    if (isNpcPreview(state) && workspaceRouter_.modelOptions().showSolid &&
        !state.viewerColorPick && !state.npcScaleTool && !moving && inside &&
        ImGui::IsWindowHovered() && !ImGui::IsAnyItemActive() &&
        !ImGui::IsMouseDown(ImGuiMouseButton_Right) && !ImGui::IsMouseDown(ImGuiMouseButton_Middle)) {
      state.npcHoveredSurface = pickNpcSurface(state,cursor.x-viewportPosition.x,cursor.y-viewportPosition.y);
      if (const auto& surface = state.npcHoveredSurface) {
        state.npcHoverChanged = !previousSurface || surface->slot != previousSurface->slot ||
            surface->dialogueHead != previousSurface->dialogueHead || surface->modelId != previousSurface->modelId;
        const bool click = ImGui::IsMouseClicked(ImGuiMouseButton_Left);
        const bool currentFrame = !click || (npcDisplayedModel_.lock() == state.activeRenderModel &&
            npcDisplayedPose_.lock() == state.activePose && npcDisplayedKey_ == state.selection.key &&
            npcDisplayedRevision_ == state.npcComponentProjectRevision);
        showNpcSurface(state,*surface,currentFrame);
        if (state.explorerGeometryAvailable && currentFrame) {
          ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
          if (click) state.requestNpcComponent(surface->slot,surface->modelId,
              surface->dialogueHead,false,surface->faceIndex);
        }
      }
    }
    if (state.readOnlyViewer && state.explorerRecolorAvailable && state.viewerColorPick &&
        !moving && inside && ImGui::IsWindowHovered() && !ImGui::IsAnyItemActive()) {
      ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
      if (ImGui::IsKeyPressed(ImGuiKey_Escape)) state.viewerColorPick=false;
      else if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && state.activeModel && state.activeRenderModel) {
        eld::render::RenderScene scene;
        scene.camera=state.camera;
        scene.camera.viewportWidth=state.viewportWidth;
        scene.camera.viewportHeight=state.viewportHeight;
        eld::render::RenderObject object;
        object.model=state.activeRenderModel;
        object.transform=state.modelTransform;
        object.pose=state.activePose;
        scene.objects.push_back(object);
        if (const auto hit=eld::render::ScenePicker{}.pick(scene,cursor.x-viewportPosition.x,
                        cursor.y-viewportPosition.y,eld::render::PickingProjection::ModelPreview)) {
          const auto& mesh=object.model->meshes.at(hit->meshIndex);
          const auto triangle=hit->firstIndex/3;
          if (triangle<mesh.sourceFaceIds.size() && mesh.sourceFaceIds[triangle]<state.activeModel->faces.size()) {
            const auto& face=state.activeModel->faces[mesh.sourceFaceIds[triangle]];
            if (!face.textureId) {
              state.viewerPickedColor=face.provenance ? face.provenance->originalColor : face.color;
              state.viewerColorPick=false;
            } else ImGui::SetTooltip("Textured faces require a texture/material edit");
          }
        }
      }
    }
    if (shared && (state.studioGeometryTools || state.studioElementMode) &&
        !boxMode && !moving && !overHandle && inside && ImGui::IsWindowHovered() &&
        !ImGui::IsAnyItemActive() && !ImGui::IsMouseDown(ImGuiMouseButton_Right) &&
        !ImGui::IsMouseDown(ImGuiMouseButton_Middle)) {
      inspectModelPick(state,viewportPosition,viewportSize,state.activePose && animationPreviewReady_);
    }
    if (shared) {
      if (!moving) updateEditorNavigation(state, viewportPosition, viewportSize);
    } else if (!moving) renderEditorOverlay(state, viewportPosition, viewportSize);
  }

  // --------------------------------------------------------
  // IMMERSIVE CONTENT
  // --------------------------------------------------------

  switch (viewKind) {
  case ViewportViewKind::Animation:
    AnimationViewPanel{}.render(state, renderAnimationControls);
    break;

  case ViewportViewKind::Map:
    if (!state.studioWorldCanvas)
      mapViewPanel_.render(state);
    break;

  case ViewportViewKind::Npc:
  case ViewportViewKind::Location:
  case ViewportViewKind::SpotAnimation:
  case ViewportViewKind::Model:
    break; // All model viewport controls are in the top toolbar.

  case ViewportViewKind::Midi:
  case ViewportViewKind::Interface:
  case ViewportViewKind::Texture:
  case ViewportViewKind::Image:
  case ViewportViewKind::Sprite:
  case ViewportViewKind::None:
  default:
    break;
  }

  state.imageCanvas.reset();
  if (explorerCanvasAction) explorerCanvasAction(viewportPosition, viewportSize);

  // Absolute overlay children move ImGui's cursor. Restore the
  // canvas item so this child consumes the exact canvas height.
  ImGui::SetCursorScreenPos(viewportPosition);

  ImGui::Dummy(viewportSize);

  ImGui::EndChild();

  // --------------------------------------------------------
  // Display controls stay outside the 3D canvas, aligned at its bottom-left.
  if (showModelToolbar) workspaceRouter_.renderModelDisplayToolbar(state);

  // DOCKED 2D / MEDIA CONTROLS
  // --------------------------------------------------------

  if (dockedWorkspace && dockHeight > 0.0f) {
    const ImVec2 controlsPosition = ImGui::GetCursorScreenPos();

    const ImVec2 controlsSize{ImGui::GetContentRegionAvail().x, dockHeight};

    switch (viewKind) {
    case ViewportViewKind::Midi:
      midiViewPanel_.renderWorkspace(
          state, state.activeMidi.get(),
          state.midiView, midiPlayer, controlsPosition, controlsSize);
      break;

    case ViewportViewKind::Interface:
      workspaceRouter_.renderInterfaceWorkspace(state, controlsPosition,
                                                controlsSize);
      break;

    case ViewportViewKind::Texture:
      workspaceRouter_.renderTextureWorkspace(state, controlsPosition,
                                              controlsSize);
      break;

    case ViewportViewKind::Image:
    case ViewportViewKind::Sprite:
      renderImageWorkspace(state, viewKind, controlsPosition, controlsSize);
      break;

    case ViewportViewKind::None:
    case ViewportViewKind::Map:
    case ViewportViewKind::Animation:
    case ViewportViewKind::Npc:
    case ViewportViewKind::Location:
    case ViewportViewKind::SpotAnimation:
    case ViewportViewKind::Model:
    default:
      break;
    }

    // Keep the parent layout honest even though the dock uses
    // absolute placement internally.
    ImGui::SetCursorScreenPos(controlsPosition);

    ImGui::Dummy(controlsSize);
  }

  ImGui::EndChild();
}

void ViewportPanel::prepareViewport(
    SDL_Renderer *renderer,
    CacheExplorerState &state) {
  animationPreviewReady_ = false;
  if (state.activeMap) {
    if (!glViewportSurface_.prepareMap(renderer, state)) {
      state.mapViewError = glViewportSurface_.error();
    } else {
      state.mapViewError.clear();
    }
  } else if (state.activePose && state.activeRenderModel && !isNpcPreview(state)) {
    if (state.viewportWidth > 0 && state.viewportHeight > 0 && workspaceRouter_.modelOptions().showSolid) {
      eld::render::RenderScene scene;
      scene.camera = state.camera;
      scene.camera.viewportWidth = static_cast<std::uint32_t>(state.viewportWidth);
      scene.camera.viewportHeight = static_cast<std::uint32_t>(state.viewportHeight);
      scene.objects.push_back({.model = state.activeRenderModel, .transform = state.modelTransform, .pose = state.activePose});
      const auto& options=workspaceRouter_.modelOptions();
      const auto color=options.background==ModelBackground::Neutral?ui::themePalette().viewportBackground:options.backgroundColor();
      animationPreviewReady_ = glViewportSurface_.prepare(renderer, scene,
          {color[0] / 255.0f, color[1] / 255.0f, color[2] / 255.0f, color[3] / 255.0f});
    }
  } else {
    glViewportSurface_.shutdown();
  }
}

void ViewportPanel::renderViewport(
    SDL_Renderer *renderer,
    CacheExplorerState &state,
    eld::graphics::ModelLibrary &modelLibrary,
    const eld::interface::WidgetStore &interfaces,
    eld::assets::image::SpriteStore &interfaceSprites) {
  viewportRenderer_ = renderer;

  if (!viewportSurface_.ensure(renderer, state.viewportWidth,
                               state.viewportHeight)) {
    return;
  }

  if (!viewportSurface_.begin(renderer)) {
    return;
  }

  // Existing viewport render helpers use state.viewportX/Y as
  // their output origin. On the offscreen target the origin is
  // always local (0, 0), not application-window coordinates.
  const int screenViewportX = state.viewportX;

  const int screenViewportY = state.viewportY;

  state.viewportX = 0;

  state.viewportY = 0;

  struct ViewportSurfaceRestore {
    ViewportSurface &surface;
    SDL_Renderer *renderer;
    CacheExplorerState &state;

    int screenX;
    int screenY;

    ~ViewportSurfaceRestore() {
      state.viewportX = screenX;

      state.viewportY = screenY;

      surface.end(renderer);
    }
  };

  const ViewportSurfaceRestore restore{viewportSurface_, renderer, state,
                                       screenViewportX, screenViewportY};

  // Give empty/failed views a deterministic canvas instead of
  // leaking the previous frame's contents.
  const auto &viewportBackground = ui::themePalette().viewportBackground;

  SDL_SetRenderDrawColor(renderer, viewportBackground[0], viewportBackground[1],
                         viewportBackground[2], viewportBackground[3]);

  SDL_RenderClear(renderer);

  if (state.activeMap.has_value()) {
    glViewportSurface_.draw(renderer, state);

    return;
  }

  if (state.activeInterface.has_value()) {
    const InterfaceView view;

    const std::optional<InterfaceViewState> viewState =
        view.build(*state.activeInterface, interfaces);

    if (viewState.has_value()) {
      renderInterfaceView(renderer, state, *viewState, interfaceSprites,
                          modelLibrary, workspaceRouter_.interfaceOptions());
    }

    return;
  }

  if (state.activeImage.has_value()) {
    renderImage(renderer, state, state.activeImage->width, state.activeImage->height,
                state.activeImage->bytes());

    return;
  }

  if (state.activeSpritePreview) {
    renderImage(renderer, state, state.activeSpritePreview->width, state.activeSpritePreview->height,
                state.activeSpritePreview->bytes());

    return;
  }

  if (static_cast<bool>(state.activeTexture)) {
    renderImage(renderer, state, state.activeTexture->width, state.activeTexture->height, state.activeTexture->rgba,
                &workspaceRouter_.textureOptions());

    return;
  }

  if (!state.activeRenderModel) {
    return;
  }

  state.camera.viewportWidth = static_cast<std::uint32_t>(state.viewportWidth);

  state.camera.viewportHeight =
      static_cast<std::uint32_t>(state.viewportHeight);

  const SDL_Rect clip{state.viewportX, state.viewportY, state.viewportWidth,
                      state.viewportHeight};

  SDL_SetRenderClipRect(renderer, &clip);

  eld::render::RenderObject object;

  object.model = (!state.readOnlyViewer && state.selection.key.starts_with("forge/shared-model/") && state.studioDragPreview)
      ? state.studioDragPreview : state.activeRenderModel;
  object.pose = state.activePose;

  object.transform = state.modelTransform;

  // Native NPC animation and hover use the same software pass so both see
  // the current frame, including display changes made in the inspector.
  const bool npc = isNpcPreview(state);
  if (npc) {
    npcDisplayedModel_ = object.model;
    npcDisplayedPose_ = object.pose;
    npcDisplayedRevision_ = state.npcComponentProjectRevision;
    npcDisplayedKey_ = state.selection.key;
  }
  if (npc && state.viewerHighlightEnabled && (state.npcHoveredSurface || state.npcInspectorHoveredSlot)) {
    const auto& hit = state.npcHoveredSurface;
    const auto& rgb = state.viewerHighlightColor;
    const NpcSurfacePreview::Selection selected{
        hit ? hit->slot : *state.npcInspectorHoveredSlot,hit && hit->dialogueHead,
        hit ? std::optional{hit->faceIndex} : std::nullopt,
        {rgb[0],rgb[1],rgb[2]},state.viewerHighlightOpacity};
    object.model = npcPreview_.highlight(*state.activeModel,object.model,selected);
    if (object.pose) object.pose = eld::render::Pose::create(object.model,object.pose->meshes());
  } else npcPreview_ = {};

  eld::render::RenderScene scene;

  scene.camera = state.camera;

  scene.objects.push_back(object);

  addPresentationObjects(scene,state);

  const ModelViewOptions &modelOptions = workspaceRouter_.modelOptions();

  const std::array<std::uint8_t,4> background=modelOptions.background==ModelBackground::Neutral
      ?ui::themePalette().viewportBackground:modelOptions.backgroundColor();

  if (modelOptions.showSolid && state.activePose && animationPreviewReady_ && !npc) {
    glViewportSurface_.draw(renderer, state);
    SDL_SetRenderClipRect(renderer, &clip);
  } else if (modelOptions.showSolid) {
    const auto frame = eld::render::SoftwareRenderer{}.render(
        scene,
        {background[0], background[1], background[2], background[3]});
    drawSoftwarePixels(renderer, frame.color(), state.viewportX, state.viewportY);
  } else {
    SDL_SetRenderDrawColor(renderer, background[0], background[1],
                           background[2], background[3]);

    const SDL_FRect backgroundRect{static_cast<float>(state.viewportX),
                                   static_cast<float>(state.viewportY),
                                   static_cast<float>(state.viewportWidth),
                                   static_cast<float>(state.viewportHeight)};

    SDL_RenderFillRect(renderer, &backgroundRect);
  }

  if (state.activeModel.has_value() && !object.pose) {
    renderModelOverlays(renderer,*state.activeModel,state,modelOptions);
  } else if (object.model) {
    renderDocumentOverlays(renderer,*object.model,object.pose.get(),state,modelOptions);
  }

  if (!state.readOnlyViewer && state.studioSelectedMesh &&
      state.selection.key.starts_with("forge/shared-model/")) {
    const auto modelMatrix = eld::render::buildModelMatrix(state.modelTransform);
    const auto viewMatrix = eld::render::buildViewMatrix(state.camera);
    const auto projectionMatrix = eld::render::buildProjectionMatrix(state.camera);
    SDL_SetRenderDrawColor(renderer, 80, 205, 240, 255);
    for (const auto& mesh : object.model->meshes) {
      if (mesh.sourceMeshId != state.studioSelectedMesh || !mesh.bounds) continue;
      if (state.studioElementMode) {
        const auto selected = [&](std::uint32_t id) {
          return std::find(state.studioElements.begin(),state.studioElements.end(),id)!=state.studioElements.end();
        };
        const auto point = [&](std::size_t i) {
          return projectModelPoint(mesh.vertices[i].position,state,modelMatrix,viewMatrix,projectionMatrix);
        };
        const auto line = [&](const auto& a,const auto& b) {
          if (a.visible && b.visible) SDL_RenderLine(renderer,a.x,a.y,b.x,b.y);
        };
        SDL_SetRenderDrawColor(renderer,80,230,190,255);
        if (state.studioElementKind==2) {
          for (std::size_t i=0;i<mesh.sourceFaceIds.size() && i*3+2<mesh.indices.size();++i) {
            if (!selected(mesh.sourceFaceIds[i])) continue;
            const auto a=point(mesh.indices[i*3]), b=point(mesh.indices[i*3+1]), c=point(mesh.indices[i*3+2]);
            line(a,b); line(b,c); line(c,a);
          }
        } else if (mesh.sourceVertexIds.size()==mesh.vertices.size()) {
          std::map<std::uint32_t,std::size_t> indices;
          for (std::size_t i=0;i<mesh.vertices.size();++i) indices.emplace(mesh.sourceVertexIds[i],i);
          if (state.studioElementKind==0) {
            for (const auto& [id,i]:indices) {
              if (!selected(id)) continue;
              const auto p=point(i);
              if (p.visible) { SDL_FRect rect{p.x-3.f,p.y-3.f,6.f,6.f}; SDL_RenderFillRect(renderer,&rect); }
            }
          } else for (const auto& edge:mesh.sourceEdges) {
            if (selected(edge.id) && indices.contains(edge.a) && indices.contains(edge.b))
              line(point(indices.at(edge.a)),point(indices.at(edge.b)));
          }
        }
        continue;
      }
      const auto& b = *mesh.bounds;
      std::array<ModelDebugPoint, 8> corners;
      for (unsigned i=0; i<8; ++i) {
        const eld::math::Vec3 point{
          (i&1) ? b.maximum.x : b.minimum.x,
          (i&2) ? b.maximum.y : b.minimum.y,
          (i&4) ? b.maximum.z : b.minimum.z};
        corners[i] = projectModelPoint(point, state, modelMatrix, viewMatrix, projectionMatrix);
      }
      for (unsigned i=0; i<8; ++i) for (unsigned bit : {1u,2u,4u}) {
        if (i&bit) continue;
        const auto& a = corners[i];
        const auto& b = corners[i|bit];
        if (a.visible && b.visible) SDL_RenderLine(renderer,a.x,a.y,b.x,b.y);
      }
    }
  }
  drawEditorOverlaySdl(renderer, state);

  SDL_SetRenderClipRect(renderer, nullptr);
}

} // namespace eld::elforge
