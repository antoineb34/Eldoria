#pragma once

#include <cstdint>
#include <memory>
#include <vector>

namespace eld::render {

class Texture {
public:
    static std::shared_ptr<const Texture> create(std::uint32_t width, std::uint32_t height,
                                                 std::vector<std::uint8_t> rgba);

    const std::uint32_t width;
    const std::uint32_t height;
    const std::vector<std::uint8_t> rgba;

private:
    Texture(std::uint32_t width, std::uint32_t height, std::vector<std::uint8_t> rgba);
};

}
