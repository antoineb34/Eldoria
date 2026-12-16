add_executable(elclient
    main.cpp
    app/ClientOptions.cpp
    AuthoringStdio.cpp
    interface/CanvasRenderer.cpp
    interface/ClassicInterface.cpp
    interface/ClassicMinimap.cpp
    interface/ContextMenu.cpp
    interface/DamageHitsplats.cpp
    interface/ItemIconRenderer.cpp
    interface/NativeCanvasAssets.cpp
    network/ClientSession.cpp
    GameplayInterfaceAdapter.cpp
    CameraController.cpp
    Client.cpp
    ClientMultiplayer.cpp
    OnlineMovement.cpp
    PlayerController.cpp
    PlayerActionPresentation.cpp
    PlayerWorkPose.cpp
    WorldScene.cpp
    SceneryEditor.cpp
    TerrainStrokeGesture.cpp
    WorldSceneNpc.cpp
)

target_include_directories(elclient PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
)

target_link_libraries(elclient PRIVATE
    eldoria_project_content
    Eldoria::Host
    Eldoria::HostImGui
    Eldoria::Render
    Eldoria::Assets
    Eldoria::Graphics
    Eldoria::Forge
    Eldoria::Network
)

set_target_properties(elclient PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin
)

file(GENERATE
    OUTPUT "$<TARGET_FILE_DIR:elclient>/animation_bindings.csv"
    INPUT "${PROJECT_SOURCE_DIR}/content/animation_bindings.csv"
)
