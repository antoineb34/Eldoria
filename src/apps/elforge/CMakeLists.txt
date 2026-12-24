find_package(nlohmann_json 3.11 REQUIRED)

add_executable(elforge
    main.cpp

    app/ElForgeApp.cpp
    app/SdlContext.cpp
    ${PROJECT_SOURCE_DIR}/libs/imgui/backends/imgui_impl_sdlrenderer3.cpp
    studio/StudioToolbar.cpp
    play/PlaySession.cpp
    play/PlaytestProject.cpp
    play/PlaytestRuns.cpp
    play/PlaytestCommand.cpp
    authoring/terrain/TerrainStrokeGesture.cpp
    diagnostics/DiagnosticsPanel.cpp
    observation/DraftObserver.cpp
    observation/ObservationPanel.cpp
    observation/StudioDraft.cpp
    observation/StudioPreview.cpp
    observation/StudioViewport.cpp
    observation/LiveObservation.cpp
    ui/ElForgeTheme.cpp
    ui/IconButton.cpp
    ui/Carousel.cpp
    dump/AssetDumpWriter.cpp
    dump/AssetDumper.cpp
    dump/AnimationDumper.cpp
    export/AnimationExporter.cpp
    inspection/AnimationInspector.cpp
    inspection/CacheProfilePanel.cpp
    inspection/ReferenceLibrary.cpp
    inspection/ReferencePanel.cpp
    inspection/CameraBookmarks.cpp
    explorer/CacheExplorer.cpp
    explorer/CacheExplorerAssets.cpp
    explorer/CacheExplorerFollow.cpp
    explorer/CacheExplorerNpc.cpp
    explorer/CacheExplorerGameplay.cpp
    explorer/CacheExplorerInterface.cpp
    explorer/CacheExplorerDefinitions.cpp
    explorer/SequenceTimeline.cpp
    explorer/CacheExplorerImages.cpp
    explorer/CacheExplorerCanvas.cpp
    views/model/ModelEditingTools.cpp
    explorer/CacheExplorerModels.cpp
    explorer/CacheExplorerWorld.cpp
    explorer/CacheExplorerWorldTools.cpp
    explorer/WorldProceduralTools.cpp
    explorer/CacheExplorerAnimation.cpp
    explorer/CacheExplorerAnimationForge.cpp
    explorer/CacheExplorerItem.cpp
    explorer/CacheExplorerSelection.cpp
    explorer/tree/CacheTreeBuilder.cpp
    views/animation/AnimationViewPanel.cpp
    views/floor/FloorView.cpp
    views/font/FontView.cpp
    inspection/InterfaceInspector.cpp
    views/item/ItemAnimationPresets.cpp
    views/map/MapViewState.cpp
    views/map/MapView.cpp
    views/map/MapViewPanel.cpp
    views/midi/MidiView.cpp
    views/midi/MidiViewPanel.cpp
    export/MidiExporter.cpp
    views/spot_animation/SpotAnimationView.cpp

    inspection/AssetDetailsPanel.cpp
    explorer/tree/CacheTreePanel.cpp
    viewport/ViewportPanel.cpp
    viewport/ViewportSurface.cpp
    views/interface/InterfaceViewPanel.cpp
    viewport/OpenGLViewportSurface.cpp
    views/model/ModelViewPanel.cpp
    views/texture/TextureViewPanel.cpp
    viewport/ViewportWorkspaceRouter.cpp
)

target_include_directories(elforge PRIVATE
    ${PROJECT_SOURCE_DIR}/libs/imgui/backends
    ${CMAKE_CURRENT_SOURCE_DIR}
)

target_link_libraries(elforge PRIVATE
    eldoria_client_runtime
    eldoria_server
    eldoria_project_content
    Eldoria::Forge
    nlohmann_json::nlohmann_json
    Eldoria::Audio
    Eldoria::Assets
    Eldoria::Graphics
    Eldoria::Render
    Eldoria::Platform
    Eldoria::PlatformUI
)

set_target_properties(elforge PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin
)
