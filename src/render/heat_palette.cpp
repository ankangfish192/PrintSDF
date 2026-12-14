#include "render/heat_palette.h"
#include <algorithm>
#include <cmath>

namespace printsdf {
namespace {

float linear_to_srgb(float c) {
  c = std::clamp(c, 0.f, 1.f);
  return c <= 0.0031308f ? 12.92f * c : 1.055f * std::pow(c, 1.f / 2.4f) - 0.055f;
}

Vec3 oklab_to_srgb(const Vec3& lab) {
  const float l_ = lab.x + 0.3963377774f * lab.y + 0.2158037573f * lab.z;
  const float m_ = lab.x - 0.1055613458f * lab.y - 0.0638541728f * lab.z;
  const float s_ = lab.x - 0.0894841775f * lab.y - 1.2914855480f * lab.z;
  const float l = l_ * l_ * l_;
  const float m = m_ * m_ * m_;
  const float s = s_ * s_ * s_;
  const float lr = +4.0767416621f * l - 3.3077115913f * m + 0.2309699292f * s;
  const float lg = -1.2684380046f * l + 2.6097574011f * m - 0.3413193965f * s;
  const float lb = -0.0041960863f * l - 0.7034186147f * m + 1.7076147010f * s;
  return {linear_to_srgb(lr), linear_to_srgb(lg), linear_to_srgb(lb)};
}

// Perceptually uniform Oklab ramp preserving intuitive manufacturability order:
// deep ocean blue (ample) -> cyan -> emerald (safe) -> gold (near limit) -> coral -> warning red.
Vec3 ramp_color(float t) {
  static const Vec3 kOklabStops[6] = {
      {0.5003935f, -0.0173386f, -0.2145996f},  // sRGB(0.15, 0.32, 0.86) deep ocean blue
      {0.6837187f, -0.0879961f, -0.0934330f},  // sRGB(0.08, 0.66, 0.84) cyan-azure
      {0.7316323f, -0.1576852f, +0.0800082f},  // sRGB(0.16, 0.78, 0.44) emerald green
      {0.8465887f, -0.0207004f, +0.1625427f},  // sRGB(0.92, 0.80, 0.18) warm gold-yellow
      {0.7065470f, +0.1163865f, +0.1329751f},  // sRGB(0.96, 0.47, 0.14) coral-orange
      {0.5802516f, +0.1964218f, +0.1074420f},  // sRGB(0.88, 0.12, 0.10) saturated warning red
  };
  const float scaled = std::clamp(t, 0.f, 1.f) * 5.0f;
  const int i = (std::min)(4, static_cast<int>(scaled));
  return oklab_to_srgb(lerp(kOklabStops[i], kOklabStops[i + 1], scaled - static_cast<float>(i)));
}

}  // namespace

Vec3 palette(Sample s, HeatOptions opt) {
  if (!s.known() || !std::isfinite(s.value)) return {.62f, .62f, .62f};
  constexpr float kThresholdT = 0.72f;
  if (opt.mode == Mode::Thickness) {
    const float limit = (std::max)(opt.thin, 1e-4f);
    if (s.value >= limit) {
      const float m = std::clamp((s.value - limit) / (2.f * limit), 0.f, 1.f);
      const float u = (1.55f * m) / (m + 0.55f);
      return ramp_color(kThresholdT * (1.f - u));
    }
    const float r = std::clamp((limit - s.value) / (0.22f * limit), 0.f, 1.f);
    return ramp_color(kThresholdT + (1.f - kThresholdT) * (r * (2.f - r)));
  }
  const float limit = std::clamp(90.f + opt.angle, 1.f, 180.f);
  if (s.value <= limit) {
    const float m = std::clamp((limit - s.value) / limit, 0.f, 1.f);
    const float u = (1.65f * m) / (m + 0.65f);
    return ramp_color(kThresholdT * (1.f - u));
  }
  const float band = std::clamp(0.35f * (180.f - limit), 10.f, 20.f);
  const float r = std::clamp((s.value - limit) / band, 0.f, 1.f);
  return ramp_color(kThresholdT + (1.f - kThresholdT) * (r * (2.f - r)));
}

}  // namespace printsdf
