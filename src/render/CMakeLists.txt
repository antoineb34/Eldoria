add_library(eldoria_render_core STATIC
    camera/Frustum.h
    debug/RenderStats.h
    lighting/Shadows.h
    pipeline/RenderPass.h
    pipeline/RenderQueue.h
    scene/Raycast.h
    scene/SceneRay.h
    texture/ColorPixel.h
    model/Model.cpp
    scene/Raycast.cpp
    model/Pose.cpp
    scene/Transform.cpp
    camera/Projection.cpp
    texture/Texture.cpp
    backend/software/SoftwareRenderer.cpp
    backend/software/SoftwareMeshProjector.cpp
    texture/TextureSampler.cpp
    backend/software/TriangleRasterizer.cpp
)

add_library(Eldoria::RenderCore ALIAS eldoria_render_core)

target_include_directories(eldoria_render_core PUBLIC
    ${PROJECT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}
)
target_link_libraries(eldoria_render_core PUBLIC Eldoria::Math)

add_library(eldoria_render STATIC
    backend/opengl/Context.cpp
    backend/opengl/Framebuffer.cpp
    backend/opengl/OpenGLRenderer.cpp
    backend/opengl/OpenGLResources.cpp
    backend/opengl/OpenGLShaders.cpp
    backend/opengl/OpenGLDraw.cpp
    backend/opengl/OpenGLShadows.cpp
    backend/opengl/OpenGLPose.cpp
)

add_library(Eldoria::Render ALIAS eldoria_render)
target_link_libraries(eldoria_render PUBLIC
    Eldoria::RenderCore
    Eldoria::Platform
    eldoria_glad
    OpenGL::GL
)

# Applications consume the renderer without inheriting GLAD's include paths.
add_library(eldoria_renderer STATIC
    Renderer.h
    Renderer.cpp
    backend/Backend.h
    backend/opengl/OpenGLBackend.cpp
    backend/opengl/OpenGLBackend.h
    RenderSettings.h
    target/RenderTarget.h
    target/RenderTarget.cpp
)
add_library(Eldoria::Renderer ALIAS eldoria_renderer)
target_link_libraries(eldoria_renderer
    PUBLIC Eldoria::RenderCore
    PRIVATE Eldoria::Platform Eldoria::Render
)

if(ELDORIA_BUILD_EDITOR OR ELDORIA_BUILD_CLIENT)
    add_executable(eldoria_renderer_check EXCLUDE_FROM_ALL
        ${PROJECT_SOURCE_DIR}/tests/render/DesktopRendererTests.cpp)
    target_link_libraries(eldoria_renderer_check PRIVATE Eldoria::Renderer Eldoria::Render)
endif()
