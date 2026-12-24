#include <catch2/catch_test_macros.hpp>

#include "render/backend/opengl/OpenGLRenderer.h"
#include "platform/Window.h"

using namespace eld::render;

TEST_CASE("OpenGL reuses a shared texture and releases it after its last owner", "[texture]") {
    const eld::platform::Window context("Shared texture upload", 64, 64);
    REQUIRE(context.glContext() != nullptr);
    REQUIRE(gladLoadGL(reinterpret_cast<GLADloadfunc>(SDL_GL_GetProcAddress)) != 0);
    opengl::OpenGLRenderer renderer(opengl::OpenGLRenderer::Style::LitWorld);

    auto texture = Texture::create(2, 1, {255, 0, 0, 255, 0, 255, 0, 255});
    const std::weak_ptr<const Texture> lifetime = texture;
    const auto model = [&texture](Sampler sampler) {
        RenderModel geometry;
        auto& mesh = geometry.meshes.emplace_back();
        mesh.vertices = {{{-0.5f, -0.5f, -3.0f}, {}, {0, 0}},
                         {{ 0.5f, -0.5f, -3.0f}, {}, {1, 0}},
                         {{ 0.0f,  0.5f, -3.0f}, {}, {0, 1}}};
        mesh.indices = {0, 1, 2};
        mesh.sections = {{0, 3, 0}};
        geometry.materials = {{.texture = texture, .sampler = sampler, .doubleSided = true}};
        return RenderModel::create(std::move(geometry));
    };
    RenderScene scene;
    scene.camera.viewportWidth = 64;
    scene.camera.viewportHeight = 64;
    scene.objects = {{model({}), {}},
                     {model({.filter = TextureFilter::Linear, .addressU = TextureAddressMode::Clamp}), {}}};
    texture.reset();

    const auto first = renderer.render(scene, {});
    CHECK(first.drawCalls == 2);
    CHECK(first.samplerConfigurations == 2);
    CHECK(first.uniqueTextures == 1);
    CHECK(first.textureUploads == 1);
    CHECK(first.residentTextures == 1);
    CHECK(first.residentTextureBytes == 8);

    scene.objects.pop_back();
    REQUIRE_FALSE(lifetime.expired());
    const auto retained = renderer.render(scene, {});
    CHECK(retained.textureUploads == 0);
    CHECK(retained.textureReleases == 0);
    CHECK(retained.residentTextures == 1);

    scene.objects.clear();
    REQUIRE(lifetime.expired());
    scene.camera.viewportWidth = 0;
    const auto released = renderer.render(scene, {});
    CHECK(released.textureReleases == 1);
    CHECK(released.residentTextures == 0);
    CHECK(released.residentTextureBytes == 0);
    CHECK(renderer.render(scene, {}).textureReleases == 0);
    CHECK(glGetError() == GL_NO_ERROR);
}
