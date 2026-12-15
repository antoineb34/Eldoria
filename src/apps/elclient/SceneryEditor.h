#pragma once

#include <array>
#include <optional>
#include <string>
#include <vector>

#include <SDL3/SDL.h>

#include "WorldScene.h"
#include "interface/ClassicLayout.h"
#include "map/PlacementRevisions.h"
#include "map/TerrainStrokeGesture.h"

namespace eld::client {

class SceneryEditor {
public:
    struct CatalogEntry {
        std::string label;
        std::string search;
        std::uint16_t definition;
        std::uint8_t shape;
    };

    SceneryEditor(SDL_Window* window, SDL_GLContext context, eld::runtime::map::PlacementRevisions workspace,
                  const eld::map::MapLoader& maps, const eld::location::LocationLoader& definitions,
                  eld::world::World& world, WorldScene& worldScene, eld::render::ModelManager& models,
                  eld::render::RenderScene& scene, const eld::world::TerrainOrigin& origin,
                  const eld::floor::FloorLoader& floors,
                  std::unique_ptr<eld::runtime::map::TerrainAuthoring> terrainAuthoring = {});
    ~SceneryEditor();

    bool active() const { return active_; }
    void setActive(bool active);
    bool capturesKeyboard() const;
    const eld::runtime::map::PlacementEditor& placements() const { return placements_; }
    const std::vector<CatalogEntry>& catalog() const { return catalog_; }
    const std::string& revision() const { return revision_; }
    eld::runtime::map::TerrainPreview previewStroke(const eld::runtime::map::TerrainStroke& stroke) const;
    void applyStroke(eld::runtime::map::TerrainPreview preview);
    std::string applyScenery(eld::runtime::map::PlacementEdit edit);
    void stepHistory(bool redo);
    std::string saveRevision();
    const eld::map::MapLocationData& spawns(std::uint16_t region) const { return placements_.spawns(region); }
    const eld::map::TerrainData& terrain(std::uint16_t region) const { return placements_.terrain(region); }
    void setPlaytestTiles(eld::world::TilePosition player, eld::world::TilePosition spawn);
    bool input(const SDL_Event& event, const CanvasTransform& canvas, const ClassicLayout& layout);
    void update();
    void draw(const CanvasTransform& canvas, const ClassicLayout& layout);
    const std::vector<eld::render::RenderObject>& overlays() const { return overlays_; }

private:
    using Placement = eld::runtime::map::Placement;
    using PlacementGroup = eld::runtime::map::PlacementGroup;
    using PlacementEdit = eld::runtime::map::PlacementEdit;
    using PlacementId = eld::runtime::map::PlacementId;
    using LayerPosition = eld::world::TerrainLayerPosition;

    struct PendingPlacement {
        enum class Action { Transform, Duplicate, Asset, Pivot };
        Action action = Action::Transform;
        std::optional<Placement> asset;
        LayerPosition pivot;
        int offsetX = 0;
        int offsetY = 0;
        int turns = 0;
        std::optional<InterfacePoint> dragStart;
    };

    void drawTerrainControls();
    void paintSwatch(const char* label, std::optional<std::uint8_t>& floor, unsigned limit);
    void pressTerrain(InterfacePoint point);
    void moveTerrain(std::optional<InterfacePoint> point);
    void releaseTerrain(std::optional<InterfacePoint> point);
    void previewTerrain();
    void appendTerrainPreview();

    void toggle() { setActive(!active_); }
    void startMove();
    void duplicate();
    void rotate(int direction);
    void eraseSelection();
    void save();
    void transact(PlacementEdit edit);
    void select(const std::optional<Placement>& picked, bool additive, bool individual);
    std::vector<PlacementId> selectedIds() const;
    const PlacementGroup* selectedGroup() const;
    std::optional<LayerPosition> selectionPivot() const;
    void makeGroup();
    void ungroup();
    void choosePivot();
    bool validateCandidate(const PlacementEdit& edit);
    void appendPivot(LayerPosition pivot);
    void undo(bool redo);
    void applyPlacementEdit(PlacementEdit edit);
    void publish(eld::runtime::map::PlacementUpdate update);
    void cancel();
    void updateCandidate(std::optional<InterfacePoint> point);
    void acceptCandidate();
    void rebuildOverlays();
    void appendFootprint(const eld::world::Location& location, int sourcePlane, const eld::math::Vec4& color);
    eld::math::Vec3 surfacePoint(int x, int y, int plane, float u, float v) const;
    std::optional<Placement> selected() const;
    std::optional<InterfacePoint> worldPixel(const CanvasTransform& canvas, const ClassicLayout& layout,
                                             float x, float y) const;

    SDL_Window* window_;
    eld::runtime::map::PlacementRevisions workspace_;
    std::unique_ptr<eld::runtime::map::TerrainAuthoring> terrainAuthoring_;
    eld::runtime::map::PlacementEditor placements_;
    const eld::floor::FloorLoader& floors_;
    const eld::location::LocationLoader& definitions_;
    eld::world::World& world_;
    WorldScene& worldScene_;
    eld::render::RenderScene& scene_;
    const eld::world::TerrainOrigin& origin_;
    eld::render::OwnedModels overlayModels_;

    bool active_ = false;
    bool terrainMode_ = false;
    bool terrainPreviewDirty_ = false;
    eld::runtime::map::TerrainBrush brush_;
    eld::runtime::map::TerrainStrokeGesture terrainGesture_;
    std::optional<eld::runtime::map::TerrainPreview> terrainPreview_;
    bool overlayDirty_ = true;
    int sourceLayer_ = -1;
    std::vector<PlacementId> selection_;
    std::optional<PendingPlacement> pending_;
    std::optional<PlacementEdit> candidate_;
    std::optional<LayerPosition> candidateTarget_;
    std::optional<InterfacePoint> pointer_;
    bool pointerChanged_ = false;
    bool candidateValid_ = false;
    bool showCollision_ = true;
    std::string status_;
    std::string candidateStatus_;
    std::string revision_;
    std::array<eld::world::TilePosition, 2> protectedTiles_{};
    std::vector<CatalogEntry> catalog_;
    std::vector<const CatalogEntry*> filteredCatalog_;
    std::array<char, 128> search_{};
    std::vector<eld::render::RenderObject> overlays_;
};

} // namespace eld::client
