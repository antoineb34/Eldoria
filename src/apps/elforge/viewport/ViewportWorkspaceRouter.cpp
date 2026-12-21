#include "viewport/ViewportWorkspaceRouter.h"

#include "explorer/CacheExplorerState.h"

namespace eld::elforge {

ViewportViewKind ViewportWorkspaceRouter::kindFor(
    const CacheExplorerState& state
) const {
    if (state.activeRenderModel && state.selection.key.starts_with("forge/shared-model/")) {
        return ViewportViewKind::Model;
    }
    if (state.activeMap.has_value()) {
        return ViewportViewKind::Map;
    }

    if (state.activeMidi) {
        return ViewportViewKind::Midi;
    }

    if (state.activeAnimation.has_value()) {
        return ViewportViewKind::Animation;
    }

    if (state.activeInterface.has_value()) {
        return ViewportViewKind::Interface;
    }

    if (static_cast<bool>(state.activeTexture)) {
        return ViewportViewKind::Texture;
    }

    if (
        state.activeLocation &&
        state.activeModel.has_value() &&
        state.activeRenderModel
    ) {
        return ViewportViewKind::Location;
    }

    if (
        state.activeSpotAnimation.has_value() &&
        state.activeModel.has_value() &&
        state.activeRenderModel
    ) {
        return ViewportViewKind::SpotAnimation;
    }

    if (
        state.activeNpc &&
        state.activeModel.has_value() &&
        state.activeRenderModel
    ) {
        return ViewportViewKind::Npc;
    }

    if (
        (state.activeModel.has_value() || state.activePose) &&
        state.activeRenderModel
    ) {
        return ViewportViewKind::Model;
    }

    if (state.activeSpritePreview) {
        return ViewportViewKind::Sprite;
    }

    if (state.activeImage.has_value()) {
        return ViewportViewKind::Image;
    }

    return ViewportViewKind::None;
}


void ViewportWorkspaceRouter::update(
    CacheExplorerState& state,
    ViewportViewKind kind
) {
    modelViewPanel_.update(
        state,
        kind ==
            ViewportViewKind::Model ||
        kind ==
            ViewportViewKind::Npc ||
        kind ==
            ViewportViewKind::Location ||
        kind ==
            ViewportViewKind::SpotAnimation
    );
}


void ViewportWorkspaceRouter::
renderInterfaceWorkspace(
    CacheExplorerState& state,
    const ImVec2& controlsPosition,
    const ImVec2& controlsSize
) {
    interfaceViewPanel_.renderWorkspace(
        state,
        state.activeInterface.has_value(),
        controlsPosition,
        controlsSize
    );
}


void ViewportWorkspaceRouter::
renderModelToolbar(
    CacheExplorerState& state
) {
    modelViewPanel_.renderToolbar(state);
}

void ViewportWorkspaceRouter::renderModelDisplayToolbar(CacheExplorerState& state) {
    modelViewPanel_.renderDisplayToolbar(state);
}


void ViewportWorkspaceRouter::
renderTextureWorkspace(
    CacheExplorerState& state,
    const ImVec2& controlsPosition,
    const ImVec2& controlsSize
) {
    textureViewPanel_.renderWorkspace(
        state,
        static_cast<bool>(state.activeTexture),
        controlsPosition,
        controlsSize
    );
}


const InterfaceViewOptions&
ViewportWorkspaceRouter::interfaceOptions() const {
    return
        interfaceViewPanel_.options();
}


const ModelViewOptions&
ViewportWorkspaceRouter::modelOptions() const {
    return
        modelViewPanel_.options();
}


const TextureViewOptions&
ViewportWorkspaceRouter::textureOptions() const {
    return
        textureViewPanel_.options();
}

}
