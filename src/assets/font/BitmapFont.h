#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace eld::font {

struct Glyph {
  std::uint16_t character = 0;

  std::uint8_t offsetX = 0;
  std::uint8_t offsetY = 0;

  std::uint16_t width = 0;
  std::uint16_t height = 0;
  std::uint16_t advance = 0;

  std::vector<std::uint8_t> alpha;
};

struct BitmapFont {
  std::uint16_t id = 0;
  std::string name;
  std::uint16_t lineHeight = 0;
  std::vector<Glyph> glyphs;
};

} // namespace eld::font
