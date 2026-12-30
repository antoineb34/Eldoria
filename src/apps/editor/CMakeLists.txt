add_executable(eldoria-editor
    main.cpp
    Options.cpp
    Application.cpp
    PlaytestLauncher.cpp
    PlaytestWorkspace.cpp
    Viewport.cpp
)

target_link_libraries(eldoria-editor PRIVATE
    Eldoria::Runtime
    Eldoria::RuntimeOffline
    Eldoria::Platform
    Eldoria::RenderUI
    Eldoria::PlatformUI
    Eldoria::Assets
    Eldoria::World
    Eldoria::Renderer
    Eldoria::Forge
)
