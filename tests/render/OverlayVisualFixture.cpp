#include "FixtureEnvironment.h"
#include "render/backend/opengl/OpenGLRenderer.h"
#include "render/model/Model.h"
#include "platform/Window.h"
#include "render/backend/opengl/Context.h"

#include <array>
#include <cstdlib>
#include <iostream>
#include <numbers>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <vector>

namespace {
using namespace eld;
using render::opengl::OpenGLRenderer;
using math::Vec3;
enum class Preset { Classic, EnhancedClassic };
constexpr int Width = 512;
constexpr int Height = 334;

void require(bool condition, const char* detail) {
    if (!condition) {
        throw std::runtime_error(detail);
    }
}

struct Frame {
    eld::render::RenderStats stats;
    std::vector<unsigned char> rgb;
};

Frame draw(OpenGLRenderer& renderer, const render::Scene& scene, Preset preset,
           GLenum expectedDepthFunc) {
    auto submitted = scene;
    if (preset == Preset::EnhancedClassic) {
        submitted.environment = eld::test::FixtureEnvironment;
        submitted.environment->waterTimeSeconds = 2.15f;
    }
    const auto stats = renderer.render(submitted, {
        .clearColor = {0.1f, 0.2f, 0.3f, 1.0f},
    });
    GLint depthFunc = 0;
    glGetIntegerv(GL_DEPTH_FUNC, &depthFunc);
    require(static_cast<GLenum>(depthFunc) == expectedDepthFunc,
            expectedDepthFunc == GL_LESS ? "LitWorld must restore GL_LESS"
                                         : "UnlitPreview must restore GL_LEQUAL");

    std::vector<unsigned char> rgb(Width * Height * 3);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, Width, Height, GL_RGB, GL_UNSIGNED_BYTE, rgb.data());
    require(glGetError() == GL_NO_ERROR, "OpenGL fixture error");
    return {stats, std::move(rgb)};
}

render::Model quad(std::array<Vec3, 4> points, Vec3 normal, math::Vec4 colour, bool unlit) {
    render::Mesh mesh;
    mesh.vertices = {
        {points[0], normal, {0,0}, colour},
        {points[1], normal, {1,0}, colour},
        {points[2], normal, {0,1}, colour},
        {points[3], normal, {1,1}, colour},
    };
    mesh.indices = {0,1,2,2,1,3};
    mesh.sections = {{0,6,0}};
    render::Material material;
    material.unlit = unlit;
    material.doubleSided = true;
    return {{std::move(mesh)}, {material}, std::nullopt};
}

// Camera, receiver and off-camera wall from the retained VisualFixtures.cpp shadowFixture.
void shadowAndOverlayFixture() {
    render::Scene scene;
    scene.camera.viewportWidth = Width;
    scene.camera.viewportHeight = Height;
    scene.camera.nearPlane = 0.15f;
    scene.camera.farPlane = 80.0f;
    scene.camera.position = {0,12,0};
    scene.camera.rotation = {-1.5707963f,0,0};
    scene.camera.verticalFov = 0.35f;
    const std::array ground{Vec3{-6,0,-6}, Vec3{6,0,-6}, Vec3{-6,0,6}, Vec3{6,0,6}};
    const auto receiver = render::Model::create(quad(ground, {0,1,0}, {0.64f,0.61f,0.55f,1}, true));
    const auto caster = render::Model::create(quad(
        {Vec3{-3.4f,4.2f,1.0f},{-3.4f,4.2f,3.0f}, {-3.4f,6.5f,1.0f},{-3.4f,6.5f,3.0f}},
        {1,0,0}, {0.84f,0.52f,0.39f,1}, false));
    // Match the receiver's vertices and indices exactly, with zero depth bias.
    // A lit opaque material makes the same geometry eligible for the shadow pass.
    const auto overlayModel = render::Model::create(quad(ground, {0,1,0}, {0.9f,0.1f,0.8f,1}, false));
    const render::Object overlay{.model = overlayModel, .overlay = true};
    scene.objects = {{receiver, {}}, {caster, {}}};

    {
        OpenGLRenderer lit(OpenGLRenderer::Style::LitWorld);
        const auto castClassic = draw(lit, scene, Preset::Classic, GL_LESS);
        const auto castEnhanced = draw(lit, scene, Preset::EnhancedClassic, GL_LESS);
        scene.objects.back().visible = false;
        const auto uncastClassic = draw(lit, scene, Preset::Classic, GL_LESS);
        const auto uncastEnhanced = draw(lit, scene, Preset::EnhancedClassic, GL_LESS);
        require(castClassic.rgb == uncastClassic.rgb, "Expected the wall to be outside the camera");
        require(castEnhanced.rgb != uncastEnhanced.rgb, "Off-screen wall must cast a visible shadow");
        require(castEnhanced.stats.shadowDrawCalls > uncastEnhanced.stats.shadowDrawCalls &&
                castEnhanced.stats.shadowTriangles > uncastEnhanced.stats.shadowTriangles,
                "Off-screen wall must submit shadow geometry");
        scene.objects.back().visible = true;

        // The ordinary opaque panel loses the equal-depth color test but can cast shadows.
        scene.objects.push_back({overlayModel, {}});
        const auto ordinaryClassic = draw(lit, scene, Preset::Classic, GL_LESS);
        const auto ordinaryEnhanced = draw(lit, scene, Preset::EnhancedClassic, GL_LESS);
        require(ordinaryClassic.rgb == castClassic.rgb, "GL_LESS must reject the ordinary equal-depth panel");
        require(ordinaryEnhanced.stats.shadowDrawCalls == castEnhanced.stats.shadowDrawCalls + 1 &&
                ordinaryEnhanced.stats.shadowTriangles == castEnhanced.stats.shadowTriangles + 2,
                "The same panel without the overlay flag must submit one shadow draw and two triangles");
        scene.objects.pop_back();

        const render::Scene overGround{scene.camera, {overlay, scene.objects[0], scene.objects[1]}};
        const render::Scene overlayReference{scene.camera, {overlay, scene.objects[1]}};
        const auto checkLitOverlay = [&](Preset preset, const Frame& baseline) {
            const auto reference = draw(lit, overlayReference, preset, GL_LESS);
            const auto composited = draw(lit, overGround, preset, GL_LESS);
            require(composited.rgb == reference.rgb && composited.rgb != baseline.rgb,
                    "LitWorld must draw the overlay over the identical-depth receiver");
            require(composited.stats.shadowDrawCalls == baseline.stats.shadowDrawCalls &&
                    composited.stats.shadowTriangles == baseline.stats.shadowTriangles,
                    "LitWorld overlay must add zero shadow submissions");
        };
        checkLitOverlay(Preset::Classic, castClassic);
        checkLitOverlay(Preset::EnhancedClassic, castEnhanced);
    }

    OpenGLRenderer preview(OpenGLRenderer::Style::UnlitPreview);
    auto previewCamera = scene.camera;
    // Preview projects along positive view Z, so flip the top-down pitch.
    previewCamera.rotation.x = std::numbers::pi_v<float> / 2.0f;
    const render::Scene previewGround{previewCamera, {{receiver, {}}}};
    const render::Scene previewReference{previewCamera, {overlay}};
    const render::Scene previewOverlay{previewCamera, {overlay, previewGround.objects.front()}};
    for (const auto preset : {Preset::Classic, Preset::EnhancedClassic}) {
        const auto baseline = draw(preview, previewGround, preset, GL_LEQUAL);
        const auto reference = draw(preview, previewReference, preset, GL_LEQUAL);
        const auto composited = draw(preview, previewOverlay, preset, GL_LEQUAL);
        require(composited.rgb == reference.rgb && composited.rgb != baseline.rgb,
                "UnlitPreview must draw the overlay over the identical-depth receiver");
        require(composited.stats.shadowDrawCalls == 0 && composited.stats.shadowTriangles == 0,
                "UnlitPreview overlay must submit zero shadow geometry");
    }
}
}

int main() {
    try {
        const auto* videoDriver = std::getenv("SDL_VIDEODRIVER");
        const auto* forceSoftware = std::getenv("LIBGL_ALWAYS_SOFTWARE");
        require(videoDriver && std::string_view(videoDriver) == "offscreen" &&
                forceSoftware && std::string_view(forceSoftware) == "1",
                "Set SDL_VIDEODRIVER=offscreen and LIBGL_ALWAYS_SOFTWARE=1 before running");
        eld::platform::Window window("Equal-depth overlay visual fixture", Width, Height,
            eld::platform::GraphicsApi::OpenGL, eld::platform::Window::Mode::Offscreen);
        render::opengl::Context context(window);
        require(context.native() != nullptr, "Could not open software OpenGL context");
        require(GLAD_GL_VERSION_3_3 != 0, "OpenGL loader failed");
        const auto* device = reinterpret_cast<const char*>(glGetString(GL_RENDERER));
        require(device && std::string_view(device).find("llvmpipe") != std::string_view::npos,
                "Fixture requires llvmpipe");
        int width = 0;
        int height = 0;
        require(SDL_GetWindowSizeInPixels(window.native(), &width, &height) &&
                width == Width && height == Height, "Unexpected framebuffer size");
        shadowAndOverlayFixture();
        std::cout << "Off-camera wall and equal-depth overlay checks passed\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
