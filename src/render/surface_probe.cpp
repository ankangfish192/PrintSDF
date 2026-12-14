#include "render/surface_probe.h"
#include <algorithm>
#include <cmath>
namespace printsdf {
// Adapted from 3d84eac:src/core/analysis.cpp (refine_to_surface, march_to_exit).
// Only the inward normal chord, never the medial or tilted-ray estimator.
Sample probe(const SdfNode& node, Vec3 p, Vec3 n, HeatOptions opt, bool quick) {
  if (opt.mode == Mode::Normal) return {};
  if (!(length(n) > 1e-6f) || !std::isfinite(length(n))) return {0, Quality::Degenerate};
  n = normalize(n);
  if (opt.mode == Mode::Overhang)
    return {std::acos(std::clamp(n.y, -1.f, 1.f)) * (180.f / 3.14159265358979323846f),
            Quality::Valid};
  float f = node.eval(p);
  for (int i = 0; i < 4 && std::abs(f) > 1e-5f; ++i) {
    auto g = node.grad(p);
    float gl = length(g);
    if (!(gl > 1e-6f)) return {0, Quality::Degenerate};
    p = p - g * (std::clamp(f / gl, -.25f, .25f) / gl);
    f = node.eval(p);
  }
  if (!std::isfinite(f) || std::abs(f) > 1e-5f) return {0, Quality::Invalid};
  n = node.normal(p);
  if (!(length(n) > .5f)) return {0, Quality::Degenerate};
  const float k = node.lipschitz();
  if (!std::isfinite(k)) return {0, Quality::Invalid};
  const float inv = 1 / std::max(1.f, k);
  float t = .0001f;
  f = node.eval(p - n * t);
  if (!std::isfinite(f)) return {0, Quality::Invalid};
  if (f >= 0) return {0, Quality::Outside};
  for (int i = 0; i < (quick ? 64 : 128); ++i) {
    float lo = t;
    t = std::min(4.f, t + std::max(.0001f, -f * inv));
    f = node.eval(p - n * t);
    if (!std::isfinite(f)) return {0, Quality::Invalid};
    if (f >= 0) {
      for (int j = 0; j < (quick ? 6 : 16) && t - lo > 1e-6f; ++j) {
        float m = (lo + t) * .5f;
        float d = node.eval(p - n * m);
        if (!std::isfinite(d)) return {0, Quality::Invalid};
        if (d < 0)
          lo = m;
        else
          t = m;
      }
      return {(lo + t) * .5f, Quality::Valid};
    }
    if (t >= 4) return {0, Quality::NoExit};
  }
  return {0, Quality::Limit};
}
}  // namespace printsdf