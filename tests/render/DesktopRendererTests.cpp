#include "platform/Window.h"
#include "render/Renderer.h"
#include "render/backend/opengl/OpenGLBackend.h"
#include "render/scene/Raycast.h"
#include <glad/gl.h>
#include <array>
#include <iostream>
#include <stdexcept>
#include <utility>
#include <vector>

namespace
{
    using namespace eld::render;
    using Pixel = std::array<unsigned char, 4>;

    void require(bool ok, const char* message)
    {
        if (!ok)
            throw std::runtime_error(message);
    }

    Pixel center(const RenderTarget& target)
    {
        const int w = target.width(), h = target.height();
        std::vector<Pixel> pixels(w * h);
        glBindTexture(GL_TEXTURE_2D, opengl::colorTexture(target));
        glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
        glBindTexture(GL_TEXTURE_2D, 0);
        return pixels[(h / 2) * w + w / 2];
    }

    Scene triangle()
    {
        Model model;
        model.materials.emplace_back().baseColor = {1, 0, 0, 1};
        auto& mesh = model.meshes.emplace_back();
        mesh.vertices.resize(3);
        mesh.vertices[0].position = {-1, -1, -3};
        mesh.vertices[1].position = {1, -1, -3};
        mesh.vertices[2].position = {0, 1, -3};
        for (auto& vertex : mesh.vertices)
        {
            vertex.normal = {0, 0, 1};
        }
        mesh.indices = {0, 1, 2};
        mesh.sections.push_back({0, 3, 0});
        Scene scene;
        scene.objects.emplace_back().model = Model::create(std::move(model));
        return scene;
    }
}

int main() try
{
    using namespace eld;
    using namespace eld::render;
    constexpr auto api = platform::GraphicsApi::OpenGL;
    platform::Window window("Renderer test", 64, 64, api, platform::Window::Mode::Offscreen);
    Renderer renderer(window, api);
    auto wide = renderer.createTarget(96, 48);
    auto tall = renderer.createTarget(48, 96);
    const auto scene = triangle();
    const Camera camera{};
    Camera shifted{};
    shifted.position.x = 20;
    RenderSettings settings;
    settings.shading = Shading::Unlit;
    settings.clearColor = math::Vec4{0, 0, 1, 1};

    glViewport(1, 2, 30, 40);
    renderer.draw(scene, camera, wide, settings);
    renderer.draw(scene, shifted, tall, settings);
    std::array<GLint, 4> viewport{};
    glGetIntegerv(GL_VIEWPORT, viewport.data());
    require(viewport == std::array<GLint, 4>{1, 2, 30, 40}, "Viewport leaked");
    require(center(wide) == Pixel{255, 0, 0, 255}, "Expected a red triangle");
    require(center(tall) == Pixel{0, 0, 255, 255}, "Expected the background");
    require(raycast(scene, camera, wide.viewport(), 48, 24).has_value(), "Picking missed");
    require(!raycast(scene, shifted, tall.viewport(), 24, 48), "Picking used the wrong view");

    wide.resize(32, 64);
    renderer.draw(scene, camera, wide, settings);
    require(wide.width() == 32 && wide.height() == 64 && center(wide)[0] == 255, "Resize failed");
    settings.shading = Shading::Normals;
    renderer.draw(scene, camera, wide, settings);
    auto normal = center(wide);
    require(normal[0] >= 126 && normal[0] <= 129 && normal[2] == 255, "Wrong normal pass");
    renderer.clear(renderer.backbuffer(), {0, 0, 0, 1});
    renderer.draw(scene, camera, renderer.backbuffer());
    require(glGetError() == GL_NO_ERROR, "OpenGL error");
    renderer.present();
    std::cout << "Renderer checks passed.\n";
    return 0;
}
catch (const std::exception& error)
{
    std::cerr << error.what() << '\n';
    return 1;
}
