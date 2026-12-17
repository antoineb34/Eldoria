add_executable(elforge
    main.cpp

    app/ElForgeApp.cpp
    studio/StudioToolbar.cpp
    play/PlaySession.cpp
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
    explorer/CacheExplorer.cpp
    explorer/CacheExplorerInterface.cpp
    explorer/CacheExplorerDefinitions.cpp
    explorer/CacheExplorerImages.cpp
    explorer/CacheExplorerModels.cpp
    explorer/CacheExplorerWorld.cpp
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
    ${CMAKE_CURRENT_SOURCE_DIR}
)

target_link_libraries(elforge PRIVATE
    eldoria_client_runtime
    eldoria_project_content
    Eldoria::Forge
    Eldoria::Audio
    Eldoria::Assets
    Eldoria::Graphics
    Eldoria::Render
    Eldoria::Host
    Eldoria::HostImGui
)

set_target_properties(elforge PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin
)
