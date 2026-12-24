add_executable(eldoria-client
    main.cpp
    Application.cpp
    Options.cpp
)

target_link_libraries(eldoria-client PRIVATE
    Eldoria::Runtime
    Eldoria::RuntimeNetwork
    Eldoria::Platform
    Eldoria::Renderer
)
