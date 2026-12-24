find_package(nlohmann_json 3.11 REQUIRED)
find_package(OpenSSL REQUIRED COMPONENTS Crypto)

find_package(Git QUIET)
if(Git_FOUND)
    execute_process(COMMAND "${GIT_EXECUTABLE}" rev-parse HEAD
        WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}" OUTPUT_VARIABLE diagnostic_git_commit
        OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
    execute_process(COMMAND "${GIT_EXECUTABLE}" rev-parse --abbrev-ref HEAD
        WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}" OUTPUT_VARIABLE diagnostic_git_branch
        OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
    foreach(ref IN ITEMS HEAD "${diagnostic_git_branch}")
        if(NOT ref STREQUAL "HEAD")
            set(ref "refs/heads/${ref}")
        endif()
        execute_process(COMMAND "${GIT_EXECUTABLE}" rev-parse --path-format=absolute --git-path "${ref}"
            WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}" OUTPUT_VARIABLE ref_file OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
        if(EXISTS "${ref_file}")
            set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${ref_file}")
        endif()
    endforeach()
endif()
configure_file(diagnostics/BuildInfo.h.in diagnostics/BuildInfo.h @ONLY)

add_library(eldoria_forge STATIC
    diagnostics/Analysis.cpp
    diagnostics/EventStore.cpp
    diagnostics/Export.cpp
    diagnostics/Privacy.cpp
    diagnostics/Telemetry.cpp
    animation/FrameEditing.cpp
    animation/FrameRecipe.cpp
    animation/ModelAnimationEditing.cpp
    animation/FrameSession.cpp
    command/CommandCatalogue.cpp
    capture/CaptureRevision.cpp
    capture/DraftCheckpoint.cpp
    capture/ImageComparison.cpp
    capture/SceneCapture.cpp
    capture/CaptureRequest.cpp
    capture/WorldDiagnostics.cpp
    command/StagedInput.cpp
    command/CommandExecutor.cpp
    command/CommandReader.cpp
    command/CommandWriter.cpp
    definition/DefinitionFields.cpp
    definition/DefinitionReferences.cpp
    definition/DefinitionSession.cpp
    image/ImageAnalysis.cpp
    image/ImageOperation.cpp
    image/ImagePreview.cpp
    image/ImageSelection.cpp
    image/ImageSession.cpp
    inspection/AssetInspection.cpp
    inspection/CacheProfile.cpp
    inspection/AssetAliases.cpp
    inspection/BinaryInspection.cpp
    inspection/SpecialistInspection.cpp
    inspection/WidgetDump.cpp
    inspection/WorldInspection.cpp
    inspection/SceneAudit.cpp
    live/ToolInspection.cpp
    live/AnimationInspection.cpp
    live/AssetActions.cpp
    live/AssetFiles.cpp
    live/AssetExport.cpp
    live/ProjectCommit.cpp
    live/ReleaseManifest.cpp
    live/ProjectInspection.cpp
    live/NpcInspection.cpp
    live/NpcModelLink.cpp
    live/DocumentIdentity.cpp
    live/DraftAuthority.cpp
    live/WorkingAssets.cpp
    live/LiveSocket.cpp
    live/GameplayAuthoring.cpp
    live/LiveWorkspace.cpp
    live/LiveService.cpp
    live/PlaytestBridge.cpp
    world/WorldSession.cpp
    world/WorldCommands.cpp
    world/WorldRecipe.cpp
    world/region/WorldRevisions.cpp
    world/terrain/TerrainEditing.cpp
    world/procedural/LayoutGeometry.cpp
    world/procedural/ProceduralTerrain.cpp
    world/procedural/Contour.cpp
    world/procedural/ProceduralPlacement.cpp
    publication/CompileOptions.cpp
    publication/PublicationPlan.cpp
    model/ModelSession.cpp
    model/Boolean.cpp
    model/Deform.cpp
    model/Material.cpp
    model/Mesh.cpp
    model/Primitive.cpp
    model/Organic.cpp
    model/Selection.cpp
    model/Topology.cpp
    model/Transform.cpp
    model/Uv.cpp
)
add_library(Eldoria::Forge ALIAS eldoria_forge)
target_include_directories(eldoria_forge PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} PRIVATE ${CMAKE_CURRENT_BINARY_DIR})
target_link_libraries(eldoria_forge PUBLIC Eldoria::Assets Eldoria::Graphics Eldoria::Render
    PRIVATE nlohmann_json::nlohmann_json OpenSSL::Crypto ZLIB::ZLIB)

if(ELDORIA_BUILD_TOOLS)
    add_subdirectory(cli)
endif()
