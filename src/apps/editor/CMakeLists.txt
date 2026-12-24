add_executable(eldoria-editor
    main.cpp
    Options.cpp
    Application.cpp
    EditorGui.cpp
    Workspace.cpp
    Playtest.cpp
    Viewport.cpp
)

target_link_libraries(eldoria-editor PRIVATE
    Eldoria::Runtime
    Eldoria::RuntimeOffline
    Eldoria::Host
    Eldoria::HostImGui
    Eldoria::Assets
    Eldoria::World
    Eldoria::Render
    Eldoria::Forge
    ${CMAKE_DL_LIBS}
)
