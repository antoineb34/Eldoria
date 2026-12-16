#include "region/terrain/ClassicTerrainAppearance.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

namespace eld::graphics::terrain {

namespace {

constexpr double ClassicGamma = 0.8;

std::uint32_t setGamma(std::uint32_t rgb, double gamma) {
  const double r = static_cast<double>((rgb >> 16) & 0xFFu) / 256.0;
  const double g = static_cast<double>((rgb >> 8) & 0xFFu) / 256.0;
  const double b = static_cast<double>(rgb & 0xFFu) / 256.0;

  const std::uint32_t outR =
      static_cast<std::uint32_t>(std::pow(r, gamma) * 256.0);
  const std::uint32_t outG =
      static_cast<std::uint32_t>(std::pow(g, gamma) * 256.0);
  const std::uint32_t outB =
      static_cast<std::uint32_t>(std::pow(b, gamma) * 256.0);

  return ((outR & 0xFFu) << 16) | ((outG & 0xFFu) << 8) | (outB & 0xFFu);
}

double hueToRgb(double p, double q, double t) {
  if (t < 0.0) {
    t += 1.0;
  }
  if (t > 1.0) {
    t -= 1.0;
  }
  if (t * 6.0 < 1.0) {
    return p + (q - p) * 6.0 * t;
  }
  if (t * 2.0 < 1.0) {
    return q;
  }
  if (t * 3.0 < 2.0) {
    return p + (q - p) * (2.0 / 3.0 - t) * 6.0;
  }
  return p;
}

const std::array<std::uint32_t, 65536> &classicPalette() {
  static const std::array<std::uint32_t, 65536> Palette = [] {
    std::array<std::uint32_t, 65536> palette{};
    std::size_t offset = 0;

    // The live client adds a tiny random gamma jitter. A deterministic
    // tool uses the nominal 0.8 client brightness so identical cache data
    // produces identical probe output every run.
    for (int y = 0; y < 512; ++y) {
      const double hue = static_cast<double>(y / 8) / 64.0 + 0.0078125;
      const double saturation = static_cast<double>(y & 7) / 8.0 + 0.0625;

      for (int x = 0; x < 128; ++x) {
        const double lightness = static_cast<double>(x) / 128.0;

        double r = lightness;
        double g = lightness;
        double b = lightness;

        if (saturation != 0.0) {
          const double q =
              lightness < 0.5 ? lightness * (saturation + 1.0)
                              : lightness + saturation - lightness * saturation;
          const double p = lightness * 2.0 - q;

          r = hueToRgb(p, q, hue + 1.0 / 3.0);
          g = hueToRgb(p, q, hue);
          b = hueToRgb(p, q, hue - 1.0 / 3.0);
        }

        const std::uint32_t intR = static_cast<std::uint32_t>(r * 256.0);
        const std::uint32_t intG = static_cast<std::uint32_t>(g * 256.0);
        const std::uint32_t intB = static_cast<std::uint32_t>(b * 256.0);
        const std::uint32_t rgb =
            ((intR & 0xFFu) << 16) | ((intG & 0xFFu) << 8) | (intB & 0xFFu);

        palette[offset++] = setGamma(rgb, ClassicGamma);
      }
    }

    return palette;
  }();

  return Palette;
}

}

std::uint32_t paletteRgb(int paletteIndex) {
  if (paletteIndex < 0 ||
      paletteIndex >= static_cast<int>(classicPalette().size())) {
    return 0;
  }

  return classicPalette()[static_cast<std::size_t>(paletteIndex)];
}

std::uint32_t
textureModulationRgb(int textureShade) {
  const int light = std::clamp(127 - textureShade, 0, 127);
  const double factor =
      std::clamp(static_cast<double>(light) / 96.0, 0.35, 1.0);

  const std::uint32_t channel = static_cast<std::uint32_t>(
      std::clamp(static_cast<int>(255.0 * factor), 0, 255));

  return (channel << 16) | (channel << 8) | channel;
}

}
