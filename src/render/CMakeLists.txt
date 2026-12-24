add_library(eldoria_render STATIC
    backend/software/SoftwareRenderer.cpp
    model/RenderModel.cpp
    picking/ScenePicker.cpp
    scene/Pose.cpp
    backend/software/SoftwareMeshProjector.cpp
    backend/software/SoftwareTextureSampler.cpp
    backend/software/TriangleRasterizer.cpp
    camera/Projection.cpp
    scene/Transform.cpp
    texture/Texture.cpp

    backend/opengl/OpenGLRenderer.cpp
    backend/opengl/OpenGLResources.cpp
    backend/opengl/OpenGLShaders.cpp
    backend/opengl/OpenGLDraw.cpp
    backend/opengl/OpenGLShadows.cpp
    backend/opengl/OpenGLPose.cpp
)

add_library(Eldoria::Render ALIAS eldoria_render)

target_include_directories(eldoria_render PUBLIC
    ${PROJECT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}
)

target_link_libraries(eldoria_render PUBLIC

    eldoria_glad

    Eldoria::Math

    SDL3::SDL3

    OpenGL::GL
    PRIVATE Eldoria::Platform

)
