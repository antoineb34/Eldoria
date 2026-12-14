add_executable(elclient
    main.cpp
    interface/CanvasRenderer.cpp
    interface/ClassicInterface.cpp
    interface/ContextMenu.cpp
    interface/ItemIconRenderer.cpp
    interface/NativeCanvasAssets.cpp
    network/ClientSession.cpp
    CameraController.cpp
    Client.cpp
    ClientMultiplayer.cpp
    OnlineMovement.cpp
    PlayerAppearanceBuilder.cpp
    PlayerController.cpp
    WorldScene.cpp
)

target_include_directories(elclient PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
)

target_link_libraries(elclient PRIVATE
    Eldoria::Host
    Eldoria::Render
    Eldoria::Assets
    Eldoria::Graphics
    Eldoria::MapRuntime
    Eldoria::Network
)

set_target_properties(elclient PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin
)
