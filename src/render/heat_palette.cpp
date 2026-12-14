#include "render/heat_palette.h"
#include <algorithm>
namespace printsdf {
// 3d84eac:src/render/heatmap.cpp
static Vec3 ramp_color(float t) {
  static const Vec3 stops[5] = {
      {0.18f, 0.28f, 0.85f},  // blue
      {0.10f, 0.75f, 0.85f},  // cyan
      {0.20f, 0.82f, 0.32f},  // green
      {0.96f, 0.82f, 0.18f},  // yellow
      {0.88f, 0.12f, 0.10f},  // red
  };
  const float scaled = std::clamp(t, 0.f, 1.f) * 4.0f;
  const int i = std::min(3, static_cast<int>(scaled));
  return lerp(stops[i], stops[i + 1], scaled - static_cast<float>(i));
}

Vec3 palette(Sample s, HeatOptions opt) {
  if (!s.known()) return {.62f, .62f, .62f};
  if (risky(s, opt)) return ramp_color(1);
  return ramp_color(opt.mode == Mode::Thickness ? .375f * (3 - s.value / opt.thin)
                                                : .75f * s.value / (90 + opt.angle));
}
}  // namespace printsdf