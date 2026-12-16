#include "RenderFixture.h"
#include "ImageComparison.h"

#include <array>
#include <iostream>
#include <string_view>

int main() {
    const eld::test::OffscreenRenderFixture fixture;
    glClearColor(1.0f, 0.0f, 1.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    std::array<std::uint8_t, 4> pixel{};
    glReadPixels(0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel.data());
    const std::array<std::uint8_t, 4> expected{255, 0, 255, 255};
    if (const auto error = eld::test::describePixelDifference(expected, pixel); !error.empty()) {
        std::cerr << error << "\n";
        return 1;
    }
    for (const auto property : {GL_VENDOR, GL_RENDERER, GL_VERSION}) {
        const auto* value = reinterpret_cast<const char*>(glGetString(property));
        if (!value || std::string_view(value).empty()) {
            std::cerr << "OpenGL driver information is unavailable\n";
            return 1;
        }
        std::cout << value << '\n';
    }
}
