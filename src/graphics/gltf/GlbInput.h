#pragma once

#include <cstdint>
#include <memory>
#include <span>

struct cgltf_data;

namespace eld::graphics::detail {
std::shared_ptr<const cgltf_data> parseGlb(std::span<const std::uint8_t> bytes);
}
