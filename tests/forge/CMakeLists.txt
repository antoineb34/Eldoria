find_package(nlohmann_json 3.11 REQUIRED)
add_executable(eldoria_gameplay_inspector_tests ${PROJECT_SOURCE_DIR}/tests/elforge/GameplayNpcFormTests.cpp)
target_compile_features(eldoria_gameplay_inspector_tests PRIVATE cxx_std_20)
target_include_directories(eldoria_gameplay_inspector_tests PRIVATE ${PROJECT_SOURCE_DIR}/src/apps/elforge)
target_link_libraries(eldoria_gameplay_inspector_tests PRIVATE nlohmann_json::nlohmann_json)
add_test(NAME "Gameplay Inspector buffers revision-checked edits" COMMAND eldoria_gameplay_inspector_tests)
set_tests_properties("Gameplay Inspector buffers revision-checked edits" PROPERTIES LABELS "unit;elforge;gameplay")

add_executable(eldoria_item_inspector_tests ${PROJECT_SOURCE_DIR}/tests/elforge/GameplayItemFormTests.cpp)
target_compile_features(eldoria_item_inspector_tests PRIVATE cxx_std_20)
target_include_directories(eldoria_item_inspector_tests PRIVATE ${PROJECT_SOURCE_DIR}/src/apps/elforge)
target_link_libraries(eldoria_item_inspector_tests PRIVATE nlohmann_json::nlohmann_json)
add_test(NAME "Item Inspector buffers weapon and starter changes" COMMAND eldoria_item_inspector_tests)
set_tests_properties("Item Inspector buffers weapon and starter changes" PROPERTIES LABELS "unit;elforge;gameplay")

add_executable(eldoria_forge_tests
    CacheProfileTests.cpp IntegrityCheckTests.cpp
    PlaytestBridgeTests.cpp
    ${PROJECT_SOURCE_DIR}/tests/elforge/ReferenceLibraryTests.cpp
    ${PROJECT_SOURCE_DIR}/src/apps/elforge/inspection/ReferenceLibrary.cpp
    ${PROJECT_SOURCE_DIR}/tests/elforge/PlaytestCommandTests.cpp
    ${PROJECT_SOURCE_DIR}/src/apps/elforge/play/PlaytestCommand.cpp
    AliasTests.cpp BinaryInspectionTests.cpp DefinitionParityTests.cpp SpecialistInspectionTests.cpp
    ${PROJECT_SOURCE_DIR}/tests/elforge/SpecialistPresentationTests.cpp
    WorldAuthorityTests.cpp WorldSeamTests.cpp
    ${PROJECT_SOURCE_DIR}/tests/elforge/WorldProceduralToolsTests.cpp
    ${PROJECT_SOURCE_DIR}/tests/elforge/SurfacePaintGestureTests.cpp
    ${PROJECT_SOURCE_DIR}/src/apps/elforge/views/map/MapViewState.cpp
    AnimationToolTests.cpp AnimationCompatibilityTests.cpp
    PixelToolTests.cpp SpriteFrameToolsTests.cpp ModelToolTests.cpp ModelPickingTests.cpp ToolInspectionTests.cpp
    AssetExportTests.cpp StagedInputTests.cpp StagedRegionTests.cpp WebpReaderTests.cpp
    DefinitionForgeTests.cpp ImageForgeTests.cpp ProceduralWorldTests.cpp ModelForgeTests.cpp ModelCopyTests.cpp NpcInspectionTests.cpp NpcModelLinkTests.cpp FrameEditingTests.cpp DocumentIdentityTests.cpp HandoffTests.cpp ProjectCommitTests.cpp ProjectPlanTests.cpp ProjectViewTests.cpp ProjectWorldTests.cpp PublicationTests.cpp DiagnosticsTests.cpp)
target_include_directories(eldoria_forge_tests PRIVATE ${PROJECT_SOURCE_DIR}/src/apps/elforge)
target_link_libraries(eldoria_forge_tests PRIVATE Eldoria::Forge Catch2::Catch2WithMain Threads::Threads nlohmann_json::nlohmann_json)
eldoria_discover_tests(eldoria_forge_tests)

add_executable(eldoria_inspection_capture_tests InspectionCaptureTests.cpp
    ${PROJECT_SOURCE_DIR}/tests/elforge/NpcComponentEditorTests.cpp
    ${PROJECT_SOURCE_DIR}/tests/elforge/NpcProvenanceTests.cpp
    ${PROJECT_SOURCE_DIR}/tests/elforge/NpcSurfacePreviewTests.cpp
    ${PROJECT_SOURCE_DIR}/tests/elforge/LiveObservationTests.cpp
    ${PROJECT_SOURCE_DIR}/tests/elforge/HostedFollowTests.cpp
    ${PROJECT_SOURCE_DIR}/tests/elforge/FollowSessionTests.cpp
    ${PROJECT_SOURCE_DIR}/src/apps/elforge/observation/LiveObservation.cpp
    ${PROJECT_SOURCE_DIR}/src/apps/elforge/observation/DraftObserver.cpp
    ${PROJECT_SOURCE_DIR}/src/apps/elforge/observation/StudioDraft.cpp
    ${PROJECT_SOURCE_DIR}/src/apps/elforge/observation/StudioPreview.cpp)
target_include_directories(eldoria_inspection_capture_tests PRIVATE ${PROJECT_SOURCE_DIR}/src/apps/elforge)
target_link_libraries(eldoria_inspection_capture_tests PRIVATE Eldoria::Forge Catch2::Catch2WithMain Threads::Threads nlohmann_json::nlohmann_json)
eldoria_discover_tests(eldoria_inspection_capture_tests PROPERTIES
    ENVIRONMENT "SDL_VIDEODRIVER=offscreen;EGL_PLATFORM=surfaceless;LIBGL_ALWAYS_SOFTWARE=1;GALLIUM_DRIVER=llvmpipe;LP_NUM_THREADS=2")

if(TARGET eldoria_forge_cli)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    if(Python3_VERSION VERSION_GREATER_EQUAL "3.10" AND CMAKE_SYSTEM_NAME STREQUAL "Linux")
        add_test(NAME "Worldbuilding Studio installs and resumes private artist sessions"
            COMMAND "${Python3_EXECUTABLE}" "-B" "${PROJECT_SOURCE_DIR}/tools/worldbuilding/test_studio.py")
        add_test(NAME "Worldbuilding Studio edits, commits and recovers a disposable 317 project"
            COMMAND "${Python3_EXECUTABLE}" "-B" "${CMAKE_CURRENT_SOURCE_DIR}/live_worldbuilding.py"
                "$<TARGET_FILE:eldoria_forge_cli>")
        add_test(NAME "Worldbuilding art board, contour and loft studies"
            COMMAND "${Python3_EXECUTABLE}" "-B" "${PROJECT_SOURCE_DIR}/tools/worldbuilding/art/test_art.py")
    endif()
    add_test(NAME "Forge detects and verifies cache layouts without opening a project"
        COMMAND "${Python3_EXECUTABLE}" "-B" "${CMAKE_CURRENT_SOURCE_DIR}/cache_profile.py"
            "$<TARGET_FILE:eldoria_forge_cli>")
    add_test(NAME "Forge records cache fixture results with declared revisions"
        COMMAND "${Python3_EXECUTABLE}" "-B" "${CMAKE_CURRENT_SOURCE_DIR}/cache_profiles_review.py"
            "$<TARGET_FILE:eldoria_forge_cli>")
    set_tests_properties("Forge detects and verifies cache layouts without opening a project"
        "Forge records cache fixture results with declared revisions" PROPERTIES
        LABELS "integration;cache-profile;native-cache" TIMEOUT 60)
    add_test(NAME "Forge catalogue matches the reviewed command and route inventory"
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/catalogue_coverage.py" "$<TARGET_FILE:eldoria_forge_cli>")
    add_test(NAME "ElForge input sites have reviewed action mappings"
        COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tests/elforge/ui_action_inventory.py" --forge "$<TARGET_FILE:eldoria_forge_cli>")
    add_test(NAME "Live Forge inspects specialist assets, exports bytes and updates aliases"
        COMMAND "${Python3_EXECUTABLE}" "-B" "${CMAKE_CURRENT_SOURCE_DIR}/live_specialists.py"
            "$<TARGET_FILE:eldoria_forge_cli>")
    set_tests_properties("Live Forge inspects specialist assets, exports bytes and updates aliases" PROPERTIES
        LABELS "e2e;native-cache;sockets;specialists" TIMEOUT 120)
    add_test(NAME "Live Forge audits scenery across a native region seam"
        COMMAND "${Python3_EXECUTABLE}" "-B" "${CMAKE_CURRENT_SOURCE_DIR}/live_audit.py"
            "$<TARGET_FILE:eldoria_forge_cli>")
    set_tests_properties("Live Forge audits scenery across a native region seam" PROPERTIES
        LABELS "e2e;native-cache;sockets;world-tools" TIMEOUT 90)
    add_test(NAME "Live Forge stages linked map previews and refreshes draft dependencies"
        COMMAND "${Python3_EXECUTABLE}" "-B" "${CMAKE_CURRENT_SOURCE_DIR}/live_scenes.py"
            "$<TARGET_FILE:eldoria_forge_cli>")
    set_tests_properties("Live Forge stages linked map previews and refreshes draft dependencies" PROPERTIES
        LABELS "e2e;native-cache;sockets;world-tools;asset-actions" TIMEOUT 180)
    add_test(NAME "Live Forge edits and reopens adjacent native regions"
        COMMAND "${Python3_EXECUTABLE}" "-B" "${CMAKE_CURRENT_SOURCE_DIR}/live_world_tools.py"
            "$<TARGET_FILE:eldoria_forge_cli>")
    set_tests_properties("Live Forge edits and reopens adjacent native regions" PROPERTIES
        LABELS "e2e;native-cache;sockets;world-tools" TIMEOUT 180)
    add_test(NAME "Live Forge creates and commits independent map documents"
        COMMAND "${Python3_EXECUTABLE}" "-B" "${CMAKE_CURRENT_SOURCE_DIR}/live_map_documents.py"
            "$<TARGET_FILE:eldoria_forge_cli>")
    set_tests_properties("Live Forge creates and commits independent map documents" PROPERTIES
        LABELS "e2e;native-cache;sockets;map-documents" TIMEOUT 90)
    add_test(NAME "Live Forge samples native frame edits and sequence references"
        COMMAND "${Python3_EXECUTABLE}" "-B" "${CMAKE_CURRENT_SOURCE_DIR}/live_animation.py"
            "$<TARGET_FILE:eldoria_forge_cli>")
    set_tests_properties("Live Forge samples native frame edits and sequence references" PROPERTIES
        LABELS "e2e;native-cache;sockets;animation-tools" TIMEOUT 120)
    add_test(NAME "Live Forge edits meshes and paints sprite frames"
        COMMAND "${Python3_EXECUTABLE}" "-B" "${CMAKE_CURRENT_SOURCE_DIR}/live_tools.py"
            "$<TARGET_FILE:eldoria_forge_cli>")
    set_tests_properties("Live Forge edits meshes and paints sprite frames" PROPERTIES
        LABELS "e2e;native-cache;sockets;pixel-tools;model-tools" TIMEOUT 120)
    add_test(NAME "Live Forge stages and replays asset actions"
        COMMAND "${Python3_EXECUTABLE}" "-B" "${CMAKE_CURRENT_SOURCE_DIR}/live_assets.py"
            "$<TARGET_FILE:eldoria_forge_cli>")
    set_tests_properties("Live Forge stages and replays asset actions" PROPERTIES
        LABELS "e2e;native-cache;sockets;asset-actions;staged-input" TIMEOUT 120)
    add_test(NAME "Live Forge picks and edits one NPC component"
        COMMAND "${Python3_EXECUTABLE}" "-B" "${CMAKE_CURRENT_SOURCE_DIR}/live_npc.py"
            "$<TARGET_FILE:eldoria_forge_cli>")
    set_tests_properties("Live Forge picks and edits one NPC component" PROPERTIES
        LABELS "e2e;native-cache;sockets;npc-component" TIMEOUT 120)
    add_test(NAME "Live Forge playtest commands require the hosted desktop"
        COMMAND "${Python3_EXECUTABLE}" "-B" "${CMAKE_CURRENT_SOURCE_DIR}/live_playtest.py"
            "$<TARGET_FILE:eldoria_forge_cli>")
    set_tests_properties("Live Forge playtest commands require the hosted desktop" PROPERTIES
        LABELS "e2e;gameplay;playtest;sockets" TIMEOUT 90)
    add_test(NAME "Live Forge equips and awards native items"
        COMMAND "${Python3_EXECUTABLE}" "-B" "${CMAKE_CURRENT_SOURCE_DIR}/live_items.py"
            "$<TARGET_FILE:eldoria_forge_cli>")
    set_tests_properties("Live Forge equips and awards native items" PROPERTIES
        LABELS "e2e;gameplay;items;sockets" TIMEOUT 120)
    add_test(NAME "Live Forge gameplay profile authoring"
        COMMAND "${Python3_EXECUTABLE}" "-B" "${CMAKE_CURRENT_SOURCE_DIR}/live_gameplay.py"
            "$<TARGET_FILE:eldoria_forge_cli>")
    set_tests_properties("Live Forge gameplay profile authoring" PROPERTIES
        LABELS "e2e;gameplay;shared-assets;sockets" TIMEOUT 90)
    add_test(NAME "Live Forge hands off control and rejects stale queued writes"
        COMMAND "${Python3_EXECUTABLE}" "-B" "${CMAKE_CURRENT_SOURCE_DIR}/live_handoff.py"
            "$<TARGET_FILE:eldoria_forge_cli>")
    set_tests_properties("Live Forge hands off control and rejects stale queued writes" PROPERTIES
        LABELS "e2e;native-cache;sockets;handoff" TIMEOUT 90)
    add_test(NAME "Live Forge commits and prepares a release without author publication"
        COMMAND "${Python3_EXECUTABLE}" "-B" "${CMAKE_CURRENT_SOURCE_DIR}/live_commit.py"
            "$<TARGET_FILE:eldoria_forge_cli>")
    set_tests_properties("Live Forge commits and prepares a release without author publication" PROPERTIES
        LABELS "e2e;native-cache;sockets;project-commit" TIMEOUT 90)
    add_test(NAME "Live Forge resolves shared project reads across restart"
        COMMAND "${Python3_EXECUTABLE}" "-B" "${CMAKE_CURRENT_SOURCE_DIR}/live_project.py"
            "$<TARGET_FILE:eldoria_forge_cli>")
    set_tests_properties("Live Forge resolves shared project reads across restart" PROPERTIES
        LABELS "e2e;native-cache;sockets;project-view;specialists" TIMEOUT 90)
    foreach(family IN ITEMS image frame)
        add_test(NAME "Live Forge shares a managed ${family} document"
            COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/live_shared_documents.py"
                "$<TARGET_FILE:eldoria_forge_cli>" "${family}")
        set_tests_properties("Live Forge shares a managed ${family} document" PROPERTIES
            LABELS "e2e;native-cache;sockets;shared-assets" TIMEOUT 90)
    endforeach()
    add_test(NAME "Live Forge agents edit, reconnect and commit a world"
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/live_forge.py" "$<TARGET_FILE:eldoria_forge_cli>")
    set_tests_properties("Live Forge agents edit, reconnect and commit a world" PROPERTIES
        LABELS "e2e;native-cache;opengl;sockets"
        SKIP_RETURN_CODE 77
        TIMEOUT 270
        ENVIRONMENT "SDL_VIDEODRIVER=offscreen;EGL_PLATFORM=surfaceless;LIBGL_ALWAYS_SOFTWARE=1;GALLIUM_DRIVER=llvmpipe;LP_NUM_THREADS=2")
endif()

add_executable(eldoria_publisher_tests ${PROJECT_SOURCE_DIR}/tools/publisher/PublisherTests.cpp)
target_link_libraries(eldoria_publisher_tests PRIVATE Eldoria::Forge Catch2::Catch2WithMain nlohmann_json::nlohmann_json)
eldoria_discover_tests(eldoria_publisher_tests)

add_executable(eldoria_playtest_project_tests
    ${PROJECT_SOURCE_DIR}/tests/elforge/PlaytestProjectTests.cpp
    ${PROJECT_SOURCE_DIR}/src/apps/elforge/play/PlaytestProject.cpp)
target_compile_features(eldoria_playtest_project_tests PRIVATE cxx_std_20)
target_include_directories(eldoria_playtest_project_tests PRIVATE ${PROJECT_SOURCE_DIR}/src/apps/elforge)
target_link_libraries(eldoria_playtest_project_tests PRIVATE eldoria_project_content)
add_test(NAME "Playtest tabs pin independent gameplay content"
    COMMAND eldoria_playtest_project_tests "${PROJECT_SOURCE_DIR}/content")
set_tests_properties("Playtest tabs pin independent gameplay content" PROPERTIES LABELS "unit;elforge;gameplay")
