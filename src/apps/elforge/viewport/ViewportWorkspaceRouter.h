#pragma once

#include <imgui.h>

#include <cstdint>

#include "views/interface/InterfaceViewPanel.h"
#include "views/model/ModelViewPanel.h"
#include "views/texture/TextureViewPanel.h"

namespace eld::elforge {

struct CacheExplorerState;


enum class ViewportViewKind {
    None,
    Map,
    Midi,
    Animation,
    Interface,
    Npc,
    Location,
    SpotAnimation,
    Model,
    Texture,
    Image,
    Sprite
};


class ViewportWorkspaceRouter {
public:
    static ViewportViewKind kindFor(
        const CacheExplorerState& state
    );

    void update(
        CacheExplorerState& state,
        ViewportViewKind kind
    );

    void renderInterfaceWorkspace(
        CacheExplorerState& state,
        const ImVec2& controlsPosition,
        const ImVec2& controlsSize
    );

    void renderModelToolbar(CacheExplorerState& state);
    void renderModelDisplayToolbar(CacheExplorerState& state);

    void renderTextureWorkspace(
        CacheExplorerState& state,
        const ImVec2& controlsPosition,
        const ImVec2& controlsSize
    );

    const InterfaceViewOptions&
    interfaceOptions() const;

    const ModelViewOptions&
    modelOptions() const;
    void setModelOptions(const ModelViewOptions& options) { modelViewPanel_.setOptions(options); }

    const TextureViewOptions&
    textureOptions() const;
    void setTextureOptions(const TextureViewOptions& options) { textureViewPanel_.setOptions(options); }


private:
    InterfaceViewPanel interfaceViewPanel_;
    ModelViewPanel modelViewPanel_;
    TextureViewPanel textureViewPanel_;
};

}
