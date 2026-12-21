#pragma once

#include <array>
#include <cstdint>

namespace eld::elforge {

struct CacheExplorerState;


enum class ModelBackground {
    Neutral,
    Dark,
    Light
};


struct ModelViewOptions {
    bool showSolid = true;
    bool showWireframe = false;
    bool showVertices = false;
    bool showFaceNormals = false;
    bool showBounds = false;

    bool autoRotate = false;

    float autoRotateSpeed =
        0.7f;

    ModelBackground background =
        ModelBackground::Neutral;

    std::array<std::uint8_t, 4>
    backgroundColor() const;
};


class ModelViewPanel {
public:
    void update(
        CacheExplorerState& state,
        bool hasModel
    );

    // Editing controls above the scene, view/display controls below it.
    static constexpr float ToolbarHeight = 34.f;
    static float toolbarHeight(float width);
    static float displayToolbarHeight(float width);
    void renderToolbar(CacheExplorerState& state);
    void renderDisplayToolbar(CacheExplorerState& state);

    const ModelViewOptions&
    options() const;
    void setOptions(const ModelViewOptions& options) { options_ = options; }


private:
    ModelViewOptions options_;
};

}
