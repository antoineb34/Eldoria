#include <catch2/catch_test_macros.hpp>

#include "platform/Window.h"
#include "render/Renderer.h"
#include "render/target/RenderTarget.h"
#include <stdexcept>
#include <type_traits>
#include "render/scene/Scene.h"

#include <glad/gl.h>

namespace
{
    template<class T>
    concept ExposesBackend = requires(T& value) { value.backend(); };

    template<class T>
    concept ExposesContext = requires(T& value) { value.context(); };

    template<class T>
    concept ExposesWindow = requires(T& value) { value.window(); };

    static_assert(std::is_constructible_v<eld::render::Renderer, eld::platform::Window&>);
    static_assert(!std::is_constructible_v<eld::render::Renderer, const char*, int, int>);
    static_assert(!ExposesWindow<eld::render::Renderer>);
    static_assert(!ExposesBackend<eld::render::Renderer>);
    static_assert(!ExposesContext<eld::render::Renderer>);
}

TEST_CASE("Two successive renderers can use one application window", "[render][opengl]")
{
    using namespace eld::render;

    eld::platform::Window window("Renderer lifetime", 64, 64);
    auto* native = window.native();
    const auto id = SDL_GetWindowID(native);
    REQUIRE(id != 0);

    for (int attempt = 0; attempt < 2; ++attempt)
    {
        Renderer renderer(window);
        REQUIRE(SDL_GL_GetCurrentContext() != nullptr);
        REQUIRE(native == SDL_GL_GetCurrentWindow());

        eld::render::Scene scene;
        scene.camera.viewportWidth = 64;
        scene.camera.viewportHeight = 64;
        scene.clearColor = {0.0f, 1.0f, 0.0f, 1.0f};
        renderer.draw(scene);

        GLubyte pixel[4]{};
        glReadPixels(32, 32, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
        REQUIRE(glGetError() == GL_NO_ERROR);
        CHECK(pixel[0] == 0);
        CHECK(pixel[1] == 255);
        CHECK(pixel[2] == 0);
        renderer.present();
    }
    CHECK(SDL_GetWindowFromID(id) == native);
}

TEST_CASE("An offscreen target can resize and nest without a UI", "[render][opengl][target]")
{
    using namespace eld::render;
    eld::platform::Window window("Render target", 64, 64);
    Renderer renderer(window);
    RenderTarget outer(renderer);
    RenderTarget inner(renderer);
    REQUIRE_THROWS_AS(outer.resize(0, 10), std::invalid_argument);
    outer.resize(48, 32);
    inner.resize(8, 8);
    Scene scene;
    scene.clearColor = {1, 0, 0, 1};
    const auto originalWidth = scene.camera.viewportWidth;
    renderer.draw(scene, outer);
    CHECK(scene.camera.viewportWidth == originalWidth);

    const auto readRed = [] {
        GLubyte pixel[4]{};
        glReadPixels(1, 1, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
        REQUIRE(glGetError() == GL_NO_ERROR);
        return pixel[0];
    };
    outer.render([&] {
        CHECK(readRed() == 255);
        scene.clearColor = {0, 1, 0, 1};
        renderer.draw(scene, inner);
        inner.render([&] { CHECK(readRed() == 0); });
        REQUIRE_THROWS_AS(inner.render([] { throw std::logic_error("test"); }), std::logic_error);
        GLint viewport[4]{};
        glGetIntegerv(GL_VIEWPORT, viewport);
        CHECK(viewport[2] == 48);
        CHECK(viewport[3] == 32);
        CHECK(readRed() == 255);
    });
    outer.resize(24, 16);
    renderer.draw(scene, outer);
    outer.render([&] { CHECK(readRed() == 0); });
    CHECK_FALSE(renderer.raycast(scene, 1, 1));
}
