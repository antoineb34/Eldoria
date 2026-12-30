add_executable(eldoria_backend_tests BackendTests.cpp RaycastTests.cpp RenderQueueTests.cpp)
target_link_libraries(eldoria_backend_tests PRIVATE Eldoria::RenderCore Catch2::Catch2WithMain)
add_test(NAME render_backend_software COMMAND eldoria_backend_tests)

add_executable(eldoria_renderer_tests RendererTests.cpp)
target_link_libraries(eldoria_renderer_tests PRIVATE
    Eldoria::Platform Eldoria::Renderer eldoria_glad OpenGL::GL Catch2::Catch2WithMain
)
add_test(NAME renderer_lifetime COMMAND eldoria_renderer_tests)
set_tests_properties(renderer_lifetime PROPERTIES
    LABELS "visual;render;opengl"
    ENVIRONMENT "SDL_VIDEODRIVER=offscreen;EGL_PLATFORM=surfaceless;LIBGL_ALWAYS_SOFTWARE=1;GALLIUM_DRIVER=llvmpipe;LP_NUM_THREADS=2"
    TIMEOUT 60
)

add_executable(eldoria_render_resource_tests RenderResourceTests.cpp ModelDocumentTests.cpp ModelInterchangeTests.cpp AnimationTests.cpp GenericAnimationTests.cpp)
target_link_libraries(eldoria_render_resource_tests PRIVATE
    Eldoria::Graphics
    Catch2::Catch2WithMain
    Threads::Threads
)

eldoria_discover_tests(eldoria_render_resource_tests)

if(TARGET Eldoria::Forge)
    add_executable(eldoria_ground_pile_render_tests
        GroundPileRenderTests.cpp
        NpcSceneTests.cpp
        ${PROJECT_SOURCE_DIR}/src/apps/elclient/interface/CanvasRenderer.cpp
        ${PROJECT_SOURCE_DIR}/src/apps/elclient/interface/NativeCanvasAssets.cpp
        ${PROJECT_SOURCE_DIR}/src/apps/elclient/PlayerActionPresentation.cpp
        ${PROJECT_SOURCE_DIR}/src/apps/elclient/PlayerWorkPose.cpp
        ${PROJECT_SOURCE_DIR}/src/apps/elclient/WorldScene.cpp
        ${PROJECT_SOURCE_DIR}/src/apps/elclient/WorldSceneNpc.cpp
    )
    target_include_directories(eldoria_ground_pile_render_tests PRIVATE
        ${PROJECT_SOURCE_DIR}/src/apps/elclient
    )
    target_link_libraries(eldoria_ground_pile_render_tests PRIVATE
        Catch2::Catch2WithMain
        Eldoria::Graphics
        Eldoria::Render
        eldoria_project_content
        Eldoria::Forge
        Eldoria::Protocol
    )
    eldoria_discover_tests(eldoria_ground_pile_render_tests)
endif()

add_executable(eldoria_qualification_overlay_visual OverlayVisualFixture.cpp)
target_link_libraries(eldoria_qualification_overlay_visual PRIVATE
    Eldoria::Render
)
add_test(NAME qualification_overlay_visual COMMAND eldoria_qualification_overlay_visual)
set_tests_properties(qualification_overlay_visual PROPERTIES
    ENVIRONMENT "SDL_VIDEODRIVER=offscreen;EGL_PLATFORM=surfaceless;LIBGL_ALWAYS_SOFTWARE=1;GALLIUM_DRIVER=llvmpipe;LP_NUM_THREADS=2"
    TIMEOUT 70
)

add_executable(eldoria_qualification_overlay_raycast OverlayRaycastFixture.cpp)
target_link_libraries(eldoria_qualification_overlay_raycast PRIVATE
    Eldoria::Graphics
    Catch2::Catch2WithMain
)
add_test(NAME qualification_overlay_raycast COMMAND eldoria_qualification_overlay_raycast)

add_executable(eldoria_map_view_tests
    MapViewTests.cpp
    ${PROJECT_SOURCE_DIR}/src/apps/elforge/views/map/MapView.cpp
    ${PROJECT_SOURCE_DIR}/src/apps/elforge/views/map/MapViewState.cpp
)
target_include_directories(eldoria_map_view_tests PRIVATE
    ${PROJECT_SOURCE_DIR}/src/apps/elforge
)
target_link_libraries(eldoria_map_view_tests PRIVATE
    Eldoria::Graphics
    Catch2::Catch2WithMain
)
eldoria_discover_tests(eldoria_map_view_tests)

add_executable(eldoria_texture_upload_tests TextureUploadTests.cpp)
target_link_libraries(eldoria_texture_upload_tests PRIVATE
    Eldoria::Render
    Catch2::Catch2WithMain
)
add_test(NAME "OpenGL reuses a shared texture and releases it after its last owner"
    COMMAND eldoria_texture_upload_tests
)
set_tests_properties("OpenGL reuses a shared texture and releases it after its last owner" PROPERTIES
    ENVIRONMENT "SDL_VIDEODRIVER=offscreen;EGL_PLATFORM=surfaceless;LIBGL_ALWAYS_SOFTWARE=1;GALLIUM_DRIVER=llvmpipe;LP_NUM_THREADS=2"
)

add_executable(eldoria_pose_tests PoseTests.cpp)
target_link_libraries(eldoria_pose_tests PRIVATE Eldoria::Graphics Eldoria::Render Catch2::Catch2WithMain)
eldoria_discover_tests(eldoria_pose_tests PROPERTIES
    ENVIRONMENT "SDL_VIDEODRIVER=offscreen;EGL_PLATFORM=surfaceless;LIBGL_ALWAYS_SOFTWARE=1;GALLIUM_DRIVER=llvmpipe;LP_NUM_THREADS=2"
)

eldoria_label_test(qualification_overlay_visual)
eldoria_label_test(qualification_overlay_raycast)
eldoria_label_test("OpenGL reuses a shared texture and releases it after its last owner")

if(ELDORIA_BUILD_BENCHMARKS)
    add_test(NAME "Measure weighted OpenGL and CPU reference deformation"
        COMMAND eldoria_pose_tests "[.benchmark]")
    set_tests_properties("Measure weighted OpenGL and CPU reference deformation" PROPERTIES
        LABELS "benchmark;opengl;pose"
        ENVIRONMENT "SDL_VIDEODRIVER=offscreen;EGL_PLATFORM=surfaceless;LIBGL_ALWAYS_SOFTWARE=1;GALLIUM_DRIVER=llvmpipe;LP_NUM_THREADS=2")
endif()
