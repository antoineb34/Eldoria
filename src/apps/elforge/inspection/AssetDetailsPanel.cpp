#include "inspection/AssetDetailsPanel.h"
#include "definition/NativeText.h"
#include "ui/PropertyTable.h"
#include "inspection/ContextualInspector.h"
#include "dump/AnimationDumper.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <utility>

#include <imgui.h>

#include "explorer/CacheExplorerState.h"
#include "export/AnimationExporter.h"
#include "export/MidiExporter.h"

namespace eld::elforge {

namespace {

std::optional<std::pair<std::string, std::uint16_t>>
parseSpriteReference(const std::string &reference) {
  const std::size_t comma = reference.rfind(',');

  if (comma == std::string::npos) {
    return std::nullopt;
  }

  std::string name = reference.substr(0, comma);

  if (name.size() < 4 || name.substr(name.size() - 4) != ".dat") {
    name += ".dat";
  }

  std::uint16_t frameId = 0;

  const std::string frameText = reference.substr(comma + 1);

  const char *begin = frameText.data();

  const char *end = frameText.data() + frameText.size();

  const std::from_chars_result result = std::from_chars(begin, end, frameId);

  if (result.ec != std::errc{} || result.ptr != end) {
    return std::nullopt;
  }

  return std::pair<std::string, std::uint16_t>{name, frameId};
}

const char *getNodeTypeName(CacheTreeNodeType type) {
  switch (type) {
  case CacheTreeNodeType::Root:
    return "Root";

  case CacheTreeNodeType::Index:
    return "Index";

  case CacheTreeNodeType::File:
    return "File";

  case CacheTreeNodeType::Model:
    return "Model";

  case CacheTreeNodeType::Animation:
    return "Animation";

  case CacheTreeNodeType::Texture:
    return "Texture";

  case CacheTreeNodeType::Archive:
    return "Archive";

  case CacheTreeNodeType::ArchiveFile:
    return "Archive File";

  case CacheTreeNodeType::Sprite:
    return "Sprite";

  case CacheTreeNodeType::DefinitionGroup:
    return "Definition Group";

  case CacheTreeNodeType::Floor:
    return "Floor Definition";

  case CacheTreeNodeType::IdentityKit:
    return "Identity Kit";

  case CacheTreeNodeType::Location:
    return "Location";

  case CacheTreeNodeType::Npc:
    return "NPC";

  case CacheTreeNodeType::Item:
    return "Item";

  case CacheTreeNodeType::Sequence:
    return "Sequence";

  case CacheTreeNodeType::SpotAnimation:
    return "Spot Animation";

  case CacheTreeNodeType::Varp:
    return "Varp";

  case CacheTreeNodeType::Varbit:
    return "Varbit";

  case CacheTreeNodeType::Parameter:
    return "Parameter";

  case CacheTreeNodeType::Message:
    return "Message";

  case CacheTreeNodeType::MessageAnimation:
    return "Message Animation";

  case CacheTreeNodeType::Widget:
    return "Interface";

  case CacheTreeNodeType::Midi:
    return "MIDI";

  case CacheTreeNodeType::MapRegion:
    return "Map Region";

  case CacheTreeNodeType::Font:
    return "Font";

  case CacheTreeNodeType::Image:
    return "Image";

  case CacheTreeNodeType::SpriteFrame:
    return "Sprite Frame";
  }

  return "Unknown";
}

const char *mapLocKindName(std::uint8_t shape) {
  if (shape <= 3) return "Wall";
  if (shape <= 8) return "Wall Decoration";
  if (shape == 22) return "Ground Decoration";
  if (shape >= 12 && shape <= 21) return "Roof";
  return "Location";
}

const char *animationTransformTypeName(eld::assets::animation::TransformType type) {
  switch (type) {
  case eld::assets::animation::TransformType::Pivot:
    return "Pivot";
  case eld::assets::animation::TransformType::Translate:
    return "Translate";
  case eld::assets::animation::TransformType::Rotate:
    return "Rotate";
  case eld::assets::animation::TransformType::Scale:
    return "Scale";
  case eld::assets::animation::TransformType::Unknown4:
    return "Unknown 4";
  case eld::assets::animation::TransformType::Alpha:
    return "Alpha";
  default:
    return "Unknown";
  }
}

std::string buildModelDebugText(const CacheExplorerState &state,
                                const eld::assets::model::Model &model) {
  const eld::assets::model::Model &asset = model;

  std::array<int, 12> priorityCounts{};
  std::array<int, 4> renderTypeCounts{};

  int alphaFaces = 0;
  int texturedFaces = 0;

  for (const eld::assets::model::Face &face : asset.faces) {
    if (face.priority < priorityCounts.size()) {
      priorityCounts[face.priority]++;
    }

    if (face.renderType < renderTypeCounts.size()) {
      renderTypeCounts[face.renderType]++;
    }

    if (face.alpha > 0) {
      alphaFaces++;
    }

    if (face.textureId.has_value()) {
      texturedFaces++;
    }
  }

  std::string debug;

  debug += "Model Debug\n";
  debug += "===========\n";

  debug += "Selected: " + state.selection.label + "\n";

  debug += "Type: " + std::string(getNodeTypeName(state.selection.type)) + "\n";

  debug += "Index: " + std::to_string(state.selection.indexId) + "\n";

  debug += "Archive: " + std::to_string(state.selection.archiveId) + "\n";

  debug += "File: " + std::to_string(state.selection.fileId) + "\n\n";

  debug += "Vertices: " + std::to_string(asset.vertices.size()) + "\n";

  debug += "Faces: " + std::to_string(asset.faces.size()) + "\n";

  debug += "Texture mappings: " + std::to_string(asset.textureMappings.size()) +
           "\n";

  debug += "Alpha faces: " + std::to_string(alphaFaces) + "\n";

  debug += "Textured faces: " + std::to_string(texturedFaces) + "\n\n";

  debug += "Priority Buckets\n";
  debug += "----------------\n";

  for (size_t i = 0; i < priorityCounts.size(); i++) {
    debug += "Priority " + std::to_string(i) + ": " +
             std::to_string(priorityCounts[i]) + "\n";
  }

  debug += "\nRender Type Buckets\n";
  debug += "-------------------\n";

  for (size_t i = 0; i < renderTypeCounts.size(); i++) {
    debug += "RenderType " + std::to_string(i) + ": " +
             std::to_string(renderTypeCounts[i]) + "\n";
  }

  return debug;
}

} // namespace

void AssetDetailsPanel::render(CacheExplorerState &state, float width,
                               float height) {
  // Stable per-asset scroll and widget state; drafts do not own UI state.
  const auto childId = "AssetDetailsPanel###details-" + state.selection.key;
  ImGui::BeginChild(childId.c_str(), ImVec2(width, height), !state.readOnlyViewer);


  if (state.selection.key.empty()) {
    ImGui::TextDisabled("No asset selected");
    ImGui::EndChild();
    return;
  }

  if (!state.readOnlyViewer) {
    ImGui::TextWrapped("%s", state.selection.label.c_str());
    ImGui::Separator();
  }

  // Explorer uses contextual categories.
  // Studio retains its existing inspection behavior.
  if (state.readOnlyViewer) {
    ImGui::PushID(static_cast<int>(state.selection.type));

    const bool rendered = contextual::render(state);

    ImGui::PopID();

    if (rendered) {
      ImGui::EndChild();
      return;
    }
  }

  switch (state.selection.type) {
  case CacheTreeNodeType::Widget:
    ImGui::TextWrapped("Widget layout and hierarchy are read-only. You can copy the subtree dump.");
    break;
  case CacheTreeNodeType::Font:
    ImGui::TextWrapped("The glyph atlas and font metrics are read-only.");
    break;
  case CacheTreeNodeType::Midi:
    ImGui::TextWrapped("Music is read-only. You can play the track or export a MIDI file.");
    break;
  case CacheTreeNodeType::File:
  case CacheTreeNodeType::ArchiveFile:
    ImGui::TextWrapped("Cache bytes are read-only. You can inspect or export a byte range.");
    break;
  default:
    break;
  }

  if (ui::propertySection("Identity")) {
    ui::PropertyTable table("AssetIdentity");

    table.row(
        "Type", getNodeTypeName(state.selection.type));

    if (state.selection.definitionId >= 0)
        table.row("ID", state.selection.definitionId);

    if (!state.selection.name.empty())
        table.row("Name", state.selection.name);
  }

  if (ui::propertySection("Native storage", false)) {
    ui::PropertyTable table("NativeStorage");

    if (state.selection.indexId >= 0)
        table.row("Index", state.selection.indexId);

    if (state.selection.archiveId >= 0)
        table.row("Archive", state.selection.archiveId);

    if (state.selection.fileId >= 0)
        table.row("File", state.selection.fileId);

    table.row("Cache key", state.selection.key);
  }

  if (!state.assetDumpStatus.empty()) {
    ImGui::Spacing();

    ImGui::TextWrapped("%s", state.assetDumpStatus.c_str());
  }

  if (state.selection.regionId >= 0 &&
      ui::propertySection("Region storage")) {
    ui::PropertyTable table("RegionStorage");

    table.row("Region", state.selection.regionId);
    table.row("Terrain file", state.selection.terrainFileId);
    table.row("Location file", state.selection.locationFileId);
  }

  if (state.activeAnimation.has_value()) {
    const AnimationInspection &info = *state.activeAnimation;

    const eld::assets::animation::FrameSet &animation = *info.animation;

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::TextUnformatted("ANIMATION");

    ImGui::Text("ID: %u", static_cast<unsigned int>(info.fileId));

    ImGui::Text("Frames: %zu", animation.frames.size());

    ImGui::Text("Skeleton slots: %zu", animation.skeleton.slots.size());

    if (!animation.frames.empty()) {
      std::uint16_t minimumFrame = animation.frames.front().id;

      std::uint16_t maximumFrame = animation.frames.front().id;

      for (const eld::assets::animation::Frame &frame : animation.frames) {
        minimumFrame = std::min(minimumFrame, frame.id);

        maximumFrame = std::max(maximumFrame, frame.id);
      }

      ImGui::Text("Global frame IDs: %u - %u",
                  static_cast<unsigned int>(minimumFrame),
                  static_cast<unsigned int>(maximumFrame));
    }

    ImGui::Spacing();

    const std::filesystem::path dumpPath =
        state.exportPath(defaultAnimationDumpPath(info.fileId));

    if (ImGui::Button("Dump Full Asset")) {
      std::string error;

      if (dumpAnimation(info, dumpPath, error)) {
        state.animationDumpStatus = "Dumped: " + dumpPath.string();
      } else {
        state.animationDumpStatus = "Dump failed: " + error;
      }
    }

    if (!state.animationDumpStatus.empty()) {
      ImGui::TextWrapped("%s", state.animationDumpStatus.c_str());
    }
  }

  if (state.activeMidi) {
    const eld::midi::MidiData &midi = *state.activeMidi;

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::TextUnformatted("MIDI");

    ImGui::Text("ID: %u", static_cast<unsigned int>(state.selection.fileId));

    ImGui::Text("Tracks: %zu", midi.tracks.size());

    ImGui::Text("Total ticks: %u", static_cast<unsigned int>(midi.totalTicks));

    const std::uint16_t division = midi.division;

    if ((division & 0x8000u) == 0) {
      ImGui::Text("Division: %u ticks / quarter note",
                  static_cast<unsigned int>(division));
    } else {
      ImGui::Text("Division: SMPTE 0x%04X",
                  static_cast<unsigned int>(division));
    }

    ImGui::Text("Normalized size: %zu bytes", midi.bytes.size());

    ImGui::TextUnformatted("Normalized stream: Standard MIDI (MThd at byte 0)");

    const std::filesystem::path exportPath = state.exportPath(defaultMidiExportPath(state.selection.fileId));

    if (ImGui::Button("Export normalized .mid")) {
      std::string error;

      if (exportMidi(midi, exportPath, error)) {
        state.midiExportStatus = "Exported: " + exportPath.string();
      } else {
        state.midiExportStatus = "Export failed: " + error;
      }
    }

    ImGui::TextWrapped("Export path: %s", exportPath.string().c_str());

    if (!state.midiExportStatus.empty()) {
      ImGui::TextWrapped("%s", state.midiExportStatus.c_str());
    }

    if (ImGui::CollapsingHeader("Tracks")) {
      for (std::size_t index = 0; index < midi.tracks.size(); ++index) {
        ImGui::Text("Track %zu: %zu events", index,
                    midi.tracks[index].events.size());
      }
    }
  }

  if (state.activeMap.has_value()) {
    const MapViewState &map = *state.activeMap;

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::TextUnformatted("MAP REGION");

    ImGui::Text("ID: %u", static_cast<unsigned int>(map.indexEntry.regionId));

    ImGui::Text("Region coordinates: %d, %d", map.indexEntry.regionX(),
                map.indexEntry.regionY());

    ImGui::Text("World base: %d, %d", map.worldBaseX(),
                map.worldBaseY());

    ImGui::Text("Preload: %s", map.indexEntry.shouldPreload ? "yes" : "no");

    ImGui::Text("Decoded object spawns: %zu",
                map.centerTerrain.locations.size());

    ImGui::Text("Neighborhood terrain: %zu / 9", map.stats.neighborhoodRegions);

    ImGui::Text("Build time: %.2f ms", map.stats.buildMilliseconds);

    ImGui::Text("Terrain triangles: %zu (%zu buckets)",
                map.stats.terrainTriangles, map.stats.terrainDrawBuckets);

    ImGui::Text("Object triangles: %zu (%zu static buckets)",
                map.stats.locTriangles, map.stats.locDrawBuckets);

    ImGui::Text("Loc models: %zu instances, %zu parts, %zu variants",
                map.stats.locModelInstances, map.stats.locModelParts,
                map.stats.locModelVariants);

    ImGui::Text("Camera-dependent parts: %zu", map.stats.cameraDependentParts);

    if (!map.missingNeighborRegionIds.empty()) {
      ImGui::TextUnformatted("Missing neighboring regions:");

      for (const std::uint16_t regionId : map.missingNeighborRegionIds) {
        ImGui::BulletText("%u", static_cast<unsigned int>(regionId));
      }
    }

    if (state.selectedMapTile.has_value()) {
      const MapTileSelection &selection = *state.selectedMapTile;

      if (selection.plane < eld::assets::region::Region::LevelCount && selection.x >= 0 &&
          selection.x < static_cast<int>(eld::assets::region::Region::Size) &&
          selection.y >= 0 &&
          selection.y < static_cast<int>(eld::assets::region::Region::Size)) {
        const eld::assets::region::Region::Tile &tile = map.centerTerrain.tile(selection.plane, {selection.x, selection.y});

        ImGui::Spacing();
        ImGui::Separator();
        ImGui::TextUnformatted("SELECTED MAP TILE");

        ImGui::Text("Plane: %zu", selection.plane);

        ImGui::Text("Local tile: %d, %d", selection.x, selection.y);

        ImGui::Text("World tile: %d, %d",
                    map.worldBaseX() + selection.x,
                    map.worldBaseY() + selection.y);

        ImGui::Text("Height: %d", tile.height);

        if (tile.underlay == 0) {
          ImGui::TextUnformatted("Underlay raw ID: 0");
        } else {
          ImGui::Text("Underlay raw ID: %u (floor definition %d)",
                      static_cast<unsigned int>(tile.underlay),
                      static_cast<int>(tile.underlay) - 1);
        }

        if (tile.overlay == 0) {
          ImGui::TextUnformatted("Overlay raw ID: 0");
        } else {
          ImGui::Text("Overlay raw ID: %u (floor definition %d)",
                      static_cast<unsigned int>(tile.overlay),
                      static_cast<int>(tile.overlay) - 1);
        }

        ImGui::Text("Overlay shape / rotation: %u / %u",
                    static_cast<unsigned int>(tile.shape),
                    static_cast<unsigned int>(tile.rotation));

        ImGui::Text("Settings: 0x%02X",
                    static_cast<unsigned int>(tile.flags));

        if (tile.flags == 0) {
          ImGui::TextUnformatted("Flags: none");
        } else {
          ImGui::TextUnformatted("Flags:");

          if (tile.hasFlag(eld::assets::region::TileFlag::Solid)) {
            ImGui::BulletText("0x01 solid / floor clipped");
          }

          if (tile.hasFlag(eld::assets::region::TileFlag::Bridge)) {
            ImGui::BulletText("0x02 bridge");
          }

          if (tile.hasFlag(eld::assets::region::TileFlag::Roof)) {
            ImGui::BulletText("0x04 roof marker");
          }

          if (tile.hasFlag(eld::assets::region::TileFlag::ForceLevelZero)) {
            ImGui::BulletText("0x08 force draw level 0");
          }

          if (tile.hasFlag(eld::assets::region::TileFlag::LowMemoryHidden)) {
            ImGui::BulletText("0x10 low-memory hidden");
          }

          if (tile.hasFlag(eld::assets::region::TileFlag::Unknown20)) {
            ImGui::BulletText("0x20 unknown / preserved");
          }
        }
      }
    }

    if (state.selectedMapLocationOrdinal &&
        *state.selectedMapLocationOrdinal < map.region.locations().size()) {
      const auto &loc = map.region.location(*state.selectedMapLocationOrdinal);

      ImGui::Spacing();
      ImGui::Separator();
      ImGui::TextUnformatted("SELECTED MAP OBJECT");

      ImGui::Text("Loc ID: %u", static_cast<unsigned int>(loc.id));
      ImGui::Text("Placement ordinal: %zu", loc.ordinal);
      ImGui::Text("Kind: %s", mapLocKindName(loc.shape));
      ImGui::Text("Shape / rotation: %u / %u", static_cast<unsigned int>(loc.shape),
                  static_cast<unsigned int>(eld::world::quarterTurns(loc.rotation)));
      ImGui::Text("Source plane -> scene plane: %u -> %d", static_cast<unsigned int>(loc.sourcePlane), loc.tile.plane);
      const eld::world::Position local{loc.tile.x - map.worldBaseX(), loc.tile.y - map.worldBaseY()};
      const bool bridgeAttachment = loc.sourcePlane == 0 && map.region.plane(1).terrain().tile(local).flags.bridge;
      ImGui::Text("Bridge attachment: %s", bridgeAttachment ? "yes" : "no");
      ImGui::Text("Local tile: %d, %d", local.x, local.y);
      ImGui::Text("World tile: %d, %d", loc.tile.x, loc.tile.y);
      ImGui::Text("Footprint: %d x %d", loc.footprintWidth, loc.footprintLength);
      const auto point = map.locationPoint(loc);
      ImGui::Text("Preview XYZ: %.3f, %.3f, %.3f", point.x, point.y, point.z);
      ImGui::Text("Corner heights: %.3f, %.3f, %.3f, %.3f", loc.groundHeights[0],
                  loc.groundHeights[1], loc.groundHeights[2], loc.groundHeights[3]);
    }
  }

  if (state.activeInterface.has_value()) {
    const auto &widget = *state.activeInterface;

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::TextUnformatted("INTERFACE");

    ImGui::Text("ID: %u", static_cast<unsigned int>(widget.id));

    if (!state.activeInterfaceDump.empty()) {
      if (ImGui::Button("Copy interface dump")) {
        ImGui::SetClipboardText(state.activeInterfaceDump.c_str());
      }

      ImGui::SameLine();

      if (ImGui::Button("Print interface dump")) {
        ImGui::LogToTTY();
        ImGui::LogText("%s", state.activeInterfaceDump.c_str());
        ImGui::LogFinish();
      }

      if (ImGui::CollapsingHeader("Interface Dump")) {
        ImGui::TextUnformatted(state.activeInterfaceDump.c_str());
      }
    }

    if (widget.parentId.has_value()) {
      ImGui::Text("Parent: %u", static_cast<unsigned int>(*widget.parentId));
    } else {
      ImGui::TextUnformatted("Parent: (root)");
    }

    ImGui::Text("Type: %u", static_cast<unsigned int>(widget.type));

    ImGui::Text("Action type: %u",
                static_cast<unsigned int>(widget.actionType));

    ImGui::Text("Content type: %u",
                static_cast<unsigned int>(widget.contentType));

    ImGui::Text("Size: %u x %u", static_cast<unsigned int>(widget.width),
                static_cast<unsigned int>(widget.height));

    if (widget.type == 2 || widget.type == 7) {
      ImGui::Text("Slot padding: %d x %d",
                  widget.type == 2 ? widget.inventoryPaddingX : widget.itemPaddingX,
                  widget.type == 2 ? widget.inventoryPaddingY : widget.itemPaddingY);
      ImGui::TextWrapped("Items populate at runtime. The preview shows the slot layout.");
    }

    ImGui::Text("Children: %zu", widget.children.size());

    ImGui::Text("Conditions: %zu", widget.conditions.size());

    ImGui::Text("Scripts: %zu", widget.scripts.size());

    if (!widget.text.empty()) {
      ImGui::TextWrapped("Text: %s", forge::nativeTextUtf8(widget.text).c_str());
    }

    if (!widget.secondaryText.empty()) {
      ImGui::TextWrapped("Secondary text: %s", forge::nativeTextUtf8(widget.secondaryText).c_str());
    }

    if (!widget.sprite.empty()) {
      ImGui::Text("Sprite: %s", forge::nativeTextUtf8(widget.sprite).c_str());

      const auto parsedSprite = parseSpriteReference(widget.sprite);

      if (parsedSprite.has_value()) {
        ImGui::Text("Sprite Parsed: %s frame %u", parsedSprite->first.c_str(),
                    static_cast<unsigned int>(parsedSprite->second));
      } else {
        ImGui::TextUnformatted("Sprite Parsed: failed");
      }
    }

    if (!widget.secondarySprite.empty()) {
      ImGui::Text("Secondary Sprite: %s", forge::nativeTextUtf8(widget.secondarySprite).c_str());

      const auto parsedSprite = parseSpriteReference(widget.secondarySprite);

      if (parsedSprite.has_value()) {
        ImGui::Text("Secondary Sprite Parsed: %s frame %u",
                    parsedSprite->first.c_str(),
                    static_cast<unsigned int>(parsedSprite->second));
      } else {
        ImGui::TextUnformatted("Secondary Sprite Parsed: failed");
      }
    }

    if (widget.modelId.has_value()) {
      ImGui::Text("Model: %u", static_cast<unsigned int>(*widget.modelId));
    }

    if (widget.animationId.has_value()) {
      ImGui::Text("Animation: %u",
                  static_cast<unsigned int>(*widget.animationId));
    }

    if (!widget.tooltip.empty()) {
      ImGui::Text("Tooltip: %s", forge::nativeTextUtf8(widget.tooltip).c_str());
    }
  }

  if (state.activeMessage.has_value()) {
    ImGui::Spacing();
    ImGui::Separator();
    ImGui::TextUnformatted("MESSAGE");

    ImGui::Text("ID: %u", static_cast<unsigned int>(state.selection.definitionId));

    ImGui::TextUnformatted("This cache contains no message fields.");
  }

  if (state.activeMessageAnimation.has_value()) {
    ImGui::Spacing();
    ImGui::Separator();
    ImGui::TextUnformatted("MESSAGE ANIMATION");

    ImGui::Text("ID: %u",
                static_cast<unsigned int>(state.selection.definitionId));

    ImGui::TextUnformatted("This cache contains no animation fields.");
  }

  if (state.activeParameter.has_value()) {
    const auto &parameter = *state.activeParameter;

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::TextUnformatted("PARAMETER");

    ImGui::Text("ID: %u", static_cast<unsigned int>(state.selection.definitionId));

    if (parameter.type.has_value()) {
      ImGui::Text("Type: %c", *parameter.type);
    } else {
      ImGui::TextUnformatted("Type: (none)");
    }

    if (parameter.isString()) {
      ImGui::Text("Default: %s", parameter.defaultString.c_str());
    } else {
      ImGui::Text("Default: %d", parameter.defaultInteger);
    }

    ImGui::Text("Auto disable: %s", parameter.autoDisable ? "yes" : "no");
  }

  if (state.activeVarbit.has_value()) {
    const auto &varbit = *state.activeVarbit;

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::TextUnformatted("VARBIT");

    ImGui::Text("ID: %u", static_cast<unsigned int>(state.selection.definitionId));

    ImGui::Text("Name: %s",
                varbit.name.empty() ? "(none)" : varbit.name.c_str());

    if (varbit.varpId.has_value()) {
      ImGui::Text("Varp: %u", static_cast<unsigned int>(*varbit.varpId));
    }

    ImGui::Text("Bit range: %u to %u",
                static_cast<unsigned int>(varbit.leastSignificantBit),
                static_cast<unsigned int>(varbit.mostSignificantBit));

    const unsigned int bitCount =
        varbit.mostSignificantBit >= varbit.leastSignificantBit
            ? varbit.mostSignificantBit - varbit.leastSignificantBit
            : 0;

    ImGui::Text("Bit count: %u", bitCount);

    ImGui::Text("Maximum value: %u",
                bitCount < 32 ? ((1u << bitCount) - 1u) : 0xFFFFFFFFu);

    ImGui::Text("Tracked: %s", varbit.tracked ? "yes" : "no");
  }

  if (state.activeVarp.has_value()) {
    const auto &varp = *state.activeVarp;

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::TextUnformatted("VARP");

    ImGui::Text("ID: %u", static_cast<unsigned int>(state.selection.definitionId));

    ImGui::Text("Name: %s", varp.name.empty() ? "(none)" : varp.name.c_str());

    if (varp.clientCode.has_value()) {
      ImGui::Text("Client code: %u",
                  static_cast<unsigned int>(*varp.clientCode));
    }

    ImGui::Text("Tracked: %s", varp.tracked ? "yes" : "no");

    ImGui::Text("Persistent: %s", varp.persistent ? "yes" : "no");

    ImGui::Text("Active: %s", varp.active ? "yes" : "no");

    ImGui::Text("Mode: %d", static_cast<int>(varp.mode));
  }

  if (state.activeSpotAnimation.has_value()) {
    const eld::spot_animation::SpotAnimationDefinition &effect =
        state.activeSpotAnimation->definition;

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::TextUnformatted("SPOT ANIMATION");

    ImGui::Text("ID: %u", static_cast<unsigned int>(state.activeSpotAnimation->id));

    if (effect.modelId.has_value()) {
      ImGui::Text("Model: %u", static_cast<unsigned int>(*effect.modelId));
    } else {
      ImGui::TextUnformatted("Model: (none)");
    }

    if (effect.sequenceId.has_value()) {
      ImGui::Text("Sequence: %u",
                  static_cast<unsigned int>(*effect.sequenceId));
    } else {
      ImGui::TextUnformatted("Sequence: (none)");
    }

    ImGui::Text("Scale: %u, %u", static_cast<unsigned int>(effect.scaleX),
                static_cast<unsigned int>(effect.scaleY));

    ImGui::Text("Rotation: %u", static_cast<unsigned int>(effect.rotation));

    ImGui::Text("Ambient: %u", static_cast<unsigned int>(effect.ambient));

    ImGui::Text("Contrast: %u", static_cast<unsigned int>(effect.contrast));

    ImGui::TextUnformatted("Recolors:");

    bool hasRecolors = false;

    for (std::size_t index = 0; index < effect.recolorSources.size(); ++index) {
      if (effect.recolorSources[index].has_value() &&
          effect.recolorDestinations[index].has_value()) {
        hasRecolors = true;

        ImGui::BulletText(
            "%u -> %u",
            static_cast<unsigned int>(*effect.recolorSources[index]),
            static_cast<unsigned int>(*effect.recolorDestinations[index]));
      }
    }

    if (!hasRecolors) {
      ImGui::TextUnformatted("(none)");
    }
  }

  if (state.activeSequence.has_value()) {
    const eld::sequence::SequenceDefinition &sequence = *state.activeSequence;

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::TextUnformatted("SEQUENCE");

    ImGui::Text("ID: %u", static_cast<unsigned int>(state.selection.definitionId));

    ImGui::Text("Frames: %zu", sequence.frames.size());

    if (sequence.frameStep.has_value()) {
      ImGui::Text("Frame step: %u",
                  static_cast<unsigned int>(*sequence.frameStep));
    } else {
      ImGui::TextUnformatted("Frame step: (none)");
    }

    ImGui::Text("Priority: %u",
                static_cast<unsigned int>(sequence.priority));

    ImGui::Text("Maximum loops: %u",
                static_cast<unsigned int>(sequence.maximumLoops));

    ImGui::Text("Stretches: %s", sequence.stretches ? "yes" : "no");

    for (std::size_t index = 0; index < sequence.frames.size(); ++index) {
      const eld::sequence::SequenceFrameReference &frame =
          sequence.frames[index];

      if (frame.secondaryFrameId.has_value()) {
        ImGui::BulletText("%zu: primary %u, secondary %u, duration %u", index,
                          static_cast<unsigned int>(frame.primaryFrameId),
                          static_cast<unsigned int>(*frame.secondaryFrameId),
                          static_cast<unsigned int>(frame.duration));
      } else {
        ImGui::BulletText("%zu: frame %u, duration %u", index,
                          static_cast<unsigned int>(frame.primaryFrameId),
                          static_cast<unsigned int>(frame.duration));
      }
    }
  }

  if (state.activeItem.has_value()) {
    const eld::item::ItemDefinition &item = *state.activeItem;

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::TextUnformatted("ITEM");

    ImGui::Text("ID: %u", static_cast<unsigned int>(state.selection.definitionId));

    ImGui::Text("Name: %s", item.name.c_str());

    if (item.inventoryModelId.has_value()) {
      ImGui::Text("Inventory model: %u",
                  static_cast<unsigned int>(*item.inventoryModelId));
    } else {
      ImGui::TextUnformatted("Inventory model: (none)");
    }

    ImGui::Text("Value: %u", static_cast<unsigned int>(item.value));

    ImGui::Text("Stackable: %s", item.stackable ? "yes" : "no");

    ImGui::Text("Members only: %s", item.membersOnly ? "yes" : "no");

    ImGui::Text("Zoom: %u", static_cast<unsigned int>(item.zoom));

    ImGui::Text("Rotation: %u, %u, %u",
                static_cast<unsigned int>(item.rotationX),
                static_cast<unsigned int>(item.rotationY),
                static_cast<unsigned int>(item.rotationZ));

    ImGui::Text("Offset: %d, %d", static_cast<int>(item.offsetX),
                static_cast<int>(item.offsetY));

    ImGui::TextUnformatted("Inventory actions:");

    bool hasInventoryActions = false;

    for (const std::string &action : item.inventoryActions) {
      if (!action.empty()) {
        hasInventoryActions = true;
        ImGui::BulletText("%s", action.c_str());
      }
    }

    if (!hasInventoryActions) {
      ImGui::TextUnformatted("(none)");
    }

    ImGui::TextUnformatted("Ground actions:");

    bool hasGroundActions = false;

    for (const std::string &action : item.groundActions) {
      if (!action.empty()) {
        hasGroundActions = true;
        ImGui::BulletText("%s", action.c_str());
      }
    }

    if (!hasGroundActions) {
      ImGui::TextUnformatted("(none)");
    }
  }

  if (state.activeNpc) {
    const eld::npc::NpcDefinition &npc = *state.activeNpc;

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::TextUnformatted("NPC");

    ImGui::Text("ID: %u", static_cast<unsigned int>(state.selection.definitionId));

    ImGui::Text("Name: %s", npc.name.c_str());

    ImGui::Text("Combat level: %s",
                npc.combatLevel.has_value()
                    ? std::to_string(*npc.combatLevel).c_str()
                    : "(none)");

    ImGui::Text("Size: %d", static_cast<int>(npc.size));

    ImGui::Text("Models: %zu", npc.modelIds.size());

    for (const std::uint16_t modelId : npc.modelIds) {
      ImGui::BulletText("Model %u", static_cast<unsigned int>(modelId));
    }

    ImGui::Text("Idle animation: %s",
                npc.idleAnimationId.has_value()
                    ? std::to_string(*npc.idleAnimationId).c_str()
                    : "(none)");

    ImGui::Text("Walk animation: %s",
                npc.walkAnimationId.has_value()
                    ? std::to_string(*npc.walkAnimationId).c_str()
                    : "(none)");

    ImGui::Text("Scale: %u, %u", static_cast<unsigned int>(npc.scaleX),
                static_cast<unsigned int>(npc.scaleY));

    ImGui::Text("Minimap: %s", npc.visibleOnMinimap ? "visible" : "hidden");

    ImGui::Text("Clickable: %s", npc.clickable ? "yes" : "no");

    ImGui::TextUnformatted("Actions:");

    bool hasActions = false;

    for (const std::string &action : npc.actions) {
      if (!action.empty()) {
        hasActions = true;
        ImGui::BulletText("%s", action.c_str());
      }
    }

    if (!hasActions) {
      ImGui::TextUnformatted("(none)");
    }
  }

  if (state.activeLocation) {
    const eld::location::LocationDefinition &location = *state.activeLocation;

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::TextUnformatted("LOCATION");

    ImGui::Text("ID: %u", static_cast<unsigned int>(state.selection.definitionId));

    ImGui::Text("Name: %s", location.name.c_str());

    ImGui::Text("Size: %u x %u", static_cast<unsigned int>(location.width),
                static_cast<unsigned int>(location.length));

    ImGui::Text("Models: %zu", location.models.size());

    for (const eld::location::LocationModel &model : location.models) {
      if (model.type.has_value()) {
        ImGui::BulletText("Model %u, type %u",
                          static_cast<unsigned int>(model.id),
                          static_cast<unsigned int>(*model.type));
      } else {
        ImGui::BulletText("Model %u", static_cast<unsigned int>(model.id));
      }
    }

    ImGui::Text("Solid: %s", location.solid ? "yes" : "no");

    ImGui::Text("Impenetrable: %s", location.impenetrable ? "yes" : "no");

    if (location.animationId.has_value()) {
      ImGui::Text("Animation: %u",
                  static_cast<unsigned int>(*location.animationId));
    } else {
      ImGui::TextUnformatted("Animation: (none)");
    }

    ImGui::Text("Scale: %u, %u, %u", static_cast<unsigned int>(location.scaleX),
                static_cast<unsigned int>(location.scaleY),
                static_cast<unsigned int>(location.scaleZ));

    ImGui::Text("Offset: %d, %d, %d", static_cast<int>(location.offsetX),
                static_cast<int>(location.offsetY),
                static_cast<int>(location.offsetZ));

    ImGui::TextUnformatted("Actions:");

    bool hasActions = false;

    for (const std::string &action : location.actions) {
      if (!action.empty()) {
        hasActions = true;
        ImGui::BulletText("%s", action.c_str());
      }
    }

    if (!hasActions) {
      ImGui::TextUnformatted("(none)");
    }
  }

  if (state.activeIdentityKit.has_value()) {
    const eld::identity_kit::IdentityKitDefinition &kit = *state.activeIdentityKit;

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::TextUnformatted("IDENTITY KIT");

    ImGui::Text("ID: %u", static_cast<unsigned int>(state.selection.definitionId));

    if (kit.bodyPartId.has_value()) {
      ImGui::Text("Body part: %u", static_cast<unsigned int>(*kit.bodyPartId));
    } else {
      ImGui::TextUnformatted("Body part: (none)");
    }

    ImGui::Text("Selectable: %s", kit.selectable ? "yes" : "no");

    ImGui::Text("Body models: %zu", kit.modelIds.size());

    for (const std::uint16_t modelId : kit.modelIds) {
      ImGui::BulletText("Model %u", static_cast<unsigned int>(modelId));
    }

    ImGui::TextUnformatted("Recolors:");

    bool hasRecolors = false;

    for (std::size_t index = 0; index < kit.recolorSources.size(); ++index) {
      if (kit.recolorSources[index].has_value() &&
          kit.recolorDestinations[index].has_value()) {
        hasRecolors = true;

        ImGui::BulletText(
            "%u -> %u", static_cast<unsigned int>(*kit.recolorSources[index]),
            static_cast<unsigned int>(*kit.recolorDestinations[index]));
      }
    }

    if (!hasRecolors) {
      ImGui::TextUnformatted("(none)");
    }

    ImGui::TextUnformatted("Head models:");

    bool hasHeadModels = false;

    for (const std::optional<std::uint16_t> &modelId : kit.headModelIds) {
      if (modelId.has_value()) {
        hasHeadModels = true;

        ImGui::BulletText("Model %u", static_cast<unsigned int>(*modelId));
      }
    }

    if (!hasHeadModels) {
      ImGui::TextUnformatted("(none)");
    }
  }

  if (state.activeFloor.has_value()) {
    const eld::floor::FloorDefinition &floor = *state.activeFloor;

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::TextUnformatted("FLOOR");

    ImGui::Text("ID: %d", state.selection.definitionId);

    ImGui::Text("Name: %s", floor.name.empty() ? "(none)" : floor.name.c_str());

    if (floor.rgb.has_value()) {
      const std::uint32_t rgb = *floor.rgb;

      ImGui::Text("Primary RGB: #%06X", static_cast<unsigned int>(rgb));

      ImGui::ColorButton("##FloorPrimaryColor",
                         ImVec4(static_cast<float>((rgb >> 16) & 0xFF) / 255.0f,
                                static_cast<float>((rgb >> 8) & 0xFF) / 255.0f,
                                static_cast<float>(rgb & 0xFF) / 255.0f, 1.0f),
                         ImGuiColorEditFlags_NoTooltip, ImVec2(80.0f, 32.0f));
    } else {
      ImGui::TextUnformatted("Primary RGB: (none)");
    }

    if (floor.textureId.has_value()) {
      ImGui::Text("Texture ID: %u",
                  static_cast<unsigned int>(*floor.textureId));
    } else {
      ImGui::TextUnformatted("Texture ID: (none)");
    }

    if (floor.secondaryRgb.has_value()) {
      const std::uint32_t rgb = *floor.secondaryRgb;

      ImGui::Text("Secondary RGB: #%06X", static_cast<unsigned int>(rgb));

      ImGui::ColorButton("##FloorSecondaryColor",
                         ImVec4(static_cast<float>((rgb >> 16) & 0xFF) / 255.0f,
                                static_cast<float>((rgb >> 8) & 0xFF) / 255.0f,
                                static_cast<float>(rgb & 0xFF) / 255.0f, 1.0f),
                         ImGuiColorEditFlags_NoTooltip, ImVec2(80.0f, 32.0f));
    } else {
      ImGui::TextUnformatted("Secondary RGB: (none)");
    }

    ImGui::Text("Overlay: %s", floor.overlay ? "true" : "false");
    ImGui::Text("Occlude: %s", floor.occlude ? "true" : "false");
  }

  if (static_cast<bool>(state.activeTexture)) {
    const auto &texture = *state.activeTexture;

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::TextUnformatted("TEXTURE");

    ImGui::Text("Size: %u x %u", static_cast<unsigned int>(texture.width),
                static_cast<unsigned int>(texture.height));

    ImGui::Text("Decoded pixels: %zu", texture.rgba.size() / 4);
  }

  if (state.activeSpritePreview) {
    const auto &sprite = *state.activeSpritePreview;

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::TextUnformatted("SPRITE");

    ImGui::Text("Size: %u x %u", static_cast<unsigned int>(sprite.width),
                static_cast<unsigned int>(sprite.height));

    ImGui::Text("Frame: %d", std::max(state.selection.frameId, 0));

    ImGui::Text("Decoded pixels: %zu", sprite.pixels.size());
  }

  if (state.activeImage.has_value()) {
    const auto &image = *state.activeImage;

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::TextUnformatted("IMAGE");

    ImGui::Text("Size: %u x %u", static_cast<unsigned int>(image.width),
                static_cast<unsigned int>(image.height));

    ImGui::Text("Decoded pixels: %zu", image.pixels.size());
  }

  if (state.activeFont) {
    const auto &font = *state.activeFont;

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::TextUnformatted("FONT");

    ImGui::Text("Glyphs: %zu", font.glyphs.size());

    ImGui::Text("Line height: %u", static_cast<unsigned int>(font.lineHeight));
  }


  if (state.activeModel) {
    const auto& model = *state.activeModel;

    const bool standalone =
        state.selection.type == CacheTreeNodeType::Model;

    if (ui::propertySection(
            standalone ? "Geometry" : "Preview geometry",
            standalone)) {

      ui::PropertyTable table("ModelGeometry");

      table.row("Vertices", model.vertices.size());
      table.row("Faces", model.faces.size());
      table.row("Topology", "Triangles");
      table.row("Texture mappings", model.textureMappings.size());
    }

    if (ui::propertySection("Face attributes", standalone)) {
      std::size_t textured = 0;
      std::size_t transparent = 0;
      std::size_t flat = 0;
      std::size_t invalid = 0;

      for (const auto& face : model.faces) {
        if (face.textureId)
          ++textured;

        if (face.alpha != 0)
          ++transparent;

        if ((face.renderType & 1) != 0)
          ++flat;

        if (face.a >= model.vertices.size() ||
            face.b >= model.vertices.size() ||
            face.c >= model.vertices.size())
          ++invalid;
      }

      ui::PropertyTable table("FaceAttributes");

      table.row("Textured faces", textured);
      table.row("Untextured faces", model.faces.size() - textured);
      table.row("Alpha faces", transparent);
      table.row("Flat shaded", flat);
      table.row("Smooth shaded", model.faces.size() - flat);
      table.row("Invalid indices", invalid);
    }

    if (ui::propertySection("Render priorities", false)) {
      std::array<std::size_t, 12> counts{};
      std::size_t other = 0;

      for (const auto& face : model.faces) {
        if (face.priority < counts.size())
          ++counts[face.priority];
        else
          ++other;
      }

      ui::PropertyTable table("RenderPriorities");

      for (std::size_t i = 0; i < counts.size(); ++i) {
        const auto label =
            "Priority " + std::to_string(i);

        table.row(label.c_str(), counts[i]);
      }

      if (other)
        table.row("Other", other);
    }

    if (ui::propertySection("Diagnostics", false)) {
      if (ImGui::Button("Copy model report")) {
        const auto debug =
            buildModelDebugText(state, model);

        ImGui::SetClipboardText(debug.c_str());
      }

      ImGui::TextDisabled(
          "Right-click any property value to copy it.");
    }
  }

  ImGui::EndChild();
}

} // namespace eld::elforge
