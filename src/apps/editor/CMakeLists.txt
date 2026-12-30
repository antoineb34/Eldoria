add_executable(eldoria-editor
    main.cpp
    Application.h
    Application.cpp
    Options.h
    Options.cpp
)

target_link_libraries(eldoria-editor PRIVATE
    Eldoria::Platform
    Eldoria::Renderer
    Eldoria::UI
)
