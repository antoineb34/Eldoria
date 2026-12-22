find_package(nlohmann_json 3.11 REQUIRED)
add_executable(eldoria_forge_cli
    main.cpp
    CatalogueCommands.cpp
    AliasCommands.cpp
    DiagnosticsCommands.cpp
    ModelCommands.cpp
    DefinitionCommands.cpp
    FrameCommands.cpp
    WorldCommands.cpp
    InspectionCommands.cpp
    CaptureCommands.cpp
    LiveCommands.cpp
    ProceduralCommands.cpp
)
set_target_properties(eldoria_forge_cli PROPERTIES OUTPUT_NAME forge)
target_link_libraries(eldoria_forge_cli PRIVATE Eldoria::Forge nlohmann_json::nlohmann_json)

add_executable(elforge_publish ../publisher/main.cpp)
set_target_properties(elforge_publish PROPERTIES OUTPUT_NAME elforge-publish)
target_link_libraries(elforge_publish PRIVATE Eldoria::Forge nlohmann_json::nlohmann_json)
