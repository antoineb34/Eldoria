add_library(eldoria_client_runtime STATIC
    app/ClientOptions.cpp
    interface/CanvasRenderer.cpp
    interface/ClassicInterface.cpp
    interface/ClassicMinimap.cpp
    interface/ContextMenu.cpp
    interface/DamageHitsplats.cpp
    interface/ItemIconRenderer.cpp
    interface/NativeCanvasAssets.cpp
    network/ClientSession.cpp
    GameplayInterfaceAdapter.cpp
    PlaytestControl.cpp
    CameraController.cpp
    Client.cpp
    ClientMultiplayer.cpp
    OnlineMovement.cpp
    PlayerController.cpp
    PlayerActionPresentation.cpp
    PlayerWorkPose.cpp
    WorldScene.cpp
    WorldSceneNpc.cpp
)

target_include_directories(eldoria_client_runtime PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
)

target_link_libraries(eldoria_client_runtime PUBLIC
    eldoria_project_content
    Eldoria::Host
    Eldoria::HostImGui
    Eldoria::Render
    Eldoria::Assets
    Eldoria::Graphics
    Eldoria::Network
)

if(NOT ELDORIA_BUILD_CLIENT)
    return() # An editor-only build still embeds the client runtime.
endif()

add_executable(elclient main.cpp)

target_link_libraries(elclient PRIVATE
    eldoria_client_runtime
)

set_target_properties(elclient PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin
)

file(GENERATE
    OUTPUT "$<TARGET_FILE_DIR:elclient>/animation_bindings.csv"
    INPUT "${PROJECT_SOURCE_DIR}/content/animation_bindings.csv"
)
