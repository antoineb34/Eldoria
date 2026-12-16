#pragma once

#include <cstdint>

namespace eld::graphics::model {

// IDs are stable for the lifetime of the document and have no cache meaning.
using Id = std::uint32_t;

enum class Shading { Smooth, Flat, Unlit };

}
