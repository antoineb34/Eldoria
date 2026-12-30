#include "OpenGLBackend.h"
#include "Context.h"
#include "Framebuffer.h"
#include "OpenGLRenderer.h"
#include "platform/Window.h"
#include "render/backend/Backend.h"

#include <optional>
#include <stdexcept>

namespace eld::render::opengl
{
    namespace
    {
        class Surface final : public TargetStorage
        {
        public:
            explicit Surface(platform::Window& window) : window_(&window) {}
            Surface(int width, int height) : framebuffer_(std::in_place)
            {
                resize(width, height);
            }

            Viewport viewport() const override
            {
                const auto size = window_ ? window_->drawableSize()
                    : platform::Window::Size{framebuffer_->width(), framebuffer_->height()};
                return {static_cast<std::uint32_t>(size.width), static_cast<std::uint32_t>(size.height)};
            }

            void resize(int width, int height) override
            {
                if (!framebuffer_)
                    throw std::logic_error("The window controls backbuffer size");
                framebuffer_->resize(width, height);
            }

            GLuint colorTexture() const
            {
                if (!framebuffer_)
                    throw std::invalid_argument("The backbuffer cannot be sampled");
                return framebuffer_->colorTexture();
            }

            template<class Draw>
            void withTarget(Draw draw) const
            {
                if (context_ != SDL_GL_GetCurrentContext())
                    throw std::logic_error("Render target belongs to another context");
                const auto size = viewport();
                if (size.empty())
                    return;
                if (framebuffer_)
                    framebuffer_->render([&] { draw(size); });
                else
                {
                    const Framebuffer::Binding bind(0);
                    glViewport(0, 0, size.width, size.height);
                    draw(size);
                }
            }

        private:
            SDL_GLContext context_ = SDL_GL_GetCurrentContext();
            platform::Window* window_ = nullptr;
            std::optional<Framebuffer> framebuffer_;
        };

        class OpenGLBackend final : public Backend
        {
        public:
            explicit OpenGLBackend(platform::Window& window)
                : window_(window), context_(window),
                  backbuffer_(makeTarget(std::make_unique<Surface>(window))),
                  pipeline_(OpenGLRenderer::Style::LitWorld)
            {
            }

            platform::GraphicsApi graphicsApi() const noexcept override
            {
                return platform::GraphicsApi::OpenGL;
            }

            bool isCurrentFor(const platform::Window& window) const noexcept override
            {
                return &window == &window_ && SDL_GL_GetCurrentWindow() == window.native()
                    && SDL_GL_GetCurrentContext() == context_.native();
            }

            const RenderTarget& backbuffer() const override { return backbuffer_; }

            RenderTarget createTarget(int width, int height) override
            {
                requireCurrent();
                return makeTarget(std::make_unique<Surface>(width, height));
            }

            void clear(const RenderTarget& target, math::Vec4 color) override
            {
                surface(target).withTarget([&](Viewport) {
                    glDisable(GL_SCISSOR_TEST);
                    glDepthMask(GL_TRUE);
                    glClearColor(color.x, color.y, color.z, color.w);
                    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
                });
            }

            void draw(const Scene& scene, const Camera& camera, const RenderTarget& target,
                      const RenderSettings& settings) override
            {
                surface(target).withTarget([&](Viewport size) {
                    OpenGLRenderer::FrameOptions options{};
                    options.polygonMode = settings.polygonMode;
                    options.clearColor = settings.clearColor.value_or(math::Vec4{0.1f, 0.2f, 0.3f, 1});
                    if (!settings.clearColor && scene.environment)
                    {
                        const auto& fog = scene.environment->fogColor;
                        options.clearColor = {fog.x, fog.y, fog.z, 1};
                    }
                    options.shadows = settings.shadows;
                    options.textures = settings.textures;
                    options.backfaceCulling = settings.backfaceCulling;
                    options.unlit = settings.shading == Shading::Unlit;
                    if (settings.shading == Shading::Normals)
                        options.diagnostic = OpenGLRenderer::DiagnosticPass::Normals;
                    pipeline_.render(scene, camera, size, options);
                });
            }

            static GLuint texture(const RenderTarget& target)
            {
                return dynamic_cast<const Surface&>(storage(target)).colorTexture();
            }

            void present() override
            {
                requireCurrent();
                context_.present();
            }

        private:
            void requireCurrent() const
            {
                if (!isCurrentFor(window_))
                    throw std::logic_error("Renderer requires its own current context");
            }

            const Surface& surface(const RenderTarget& target) const
            {
                requireCurrent();
                return dynamic_cast<const Surface&>(storage(target));
            }

            platform::Window& window_;
            Context context_;
            RenderTarget backbuffer_;
            OpenGLRenderer pipeline_;
        };
    }

    unsigned int colorTexture(const RenderTarget& target)
    {
        return OpenGLBackend::texture(target);
    }

    std::unique_ptr<Backend> createBackend(platform::Window& window)
    {
        if (!(SDL_GetWindowFlags(window.native()) & SDL_WINDOW_OPENGL))
            throw std::invalid_argument("OpenGL requires an OpenGL window");
        return std::make_unique<OpenGLBackend>(window);
    }
}
