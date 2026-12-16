find_package(nlohmann_json 3.11 REQUIRED)
add_executable(eldoria_forge_tests DefinitionForgeTests.cpp ImageForgeTests.cpp ModelForgeTests.cpp FrameEditingTests.cpp PublicationTests.cpp)
target_link_libraries(eldoria_forge_tests PRIVATE Eldoria::Forge Catch2::Catch2WithMain nlohmann_json::nlohmann_json)
eldoria_discover_tests(eldoria_forge_tests)

add_executable(eldoria_inspection_capture_tests InspectionCaptureTests.cpp
    ${PROJECT_SOURCE_DIR}/src/apps/elforge/observation/DraftObserver.cpp
    ${PROJECT_SOURCE_DIR}/src/apps/elforge/observation/StudioDraft.cpp
    ${PROJECT_SOURCE_DIR}/src/apps/elforge/observation/StudioPreview.cpp)
target_include_directories(eldoria_inspection_capture_tests PRIVATE ${PROJECT_SOURCE_DIR}/src/apps/elforge)
target_link_libraries(eldoria_inspection_capture_tests PRIVATE Eldoria::Forge Catch2::Catch2WithMain Threads::Threads)
eldoria_discover_tests(eldoria_inspection_capture_tests PROPERTIES
    ENVIRONMENT "SDL_VIDEODRIVER=offscreen;EGL_PLATFORM=surfaceless;LIBGL_ALWAYS_SOFTWARE=1;GALLIUM_DRIVER=llvmpipe;LP_NUM_THREADS=2")
