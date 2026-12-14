#include "printsdf/stroke_builder.h"

#include <algorithm>
#include <cmath>

namespace printsdf {

Vec3 StrokeBuilder::offset_point(const Vec3& p, const Vec3& n) const {
  // Add strokes sit slightly inside the surface (material grows out), carves slightly above it.
  const float offset = (stroke_.kind == 0 ? -0.30f : 0.35f) * stroke_.radius;
  return p + n * offset;
}

float StrokeBuilder::spacing() const {
  float factor = options_.spacing_factor;
  if (factor <= 0.0f) {
    // Round sweeps can be spaced out; faceted/oriented stamps need to overlap more.
    const BrushShape shape = static_cast<BrushShape>(stroke_.shape);
    factor = (shape == BrushShape::kBall || shape == BrushShape::kCone) ? 0.35f : 0.22f;
  }
  return (std::max)(0.01f, factor * stroke_.radius);
}

void StrokeBuilder::begin(const Vec3& surface_point, const Vec3& normal,
                          const StrokeBuildOptions& options) {
  options_ = options;
  stroke_ = Stroke{};
  stroke_.kind = options.kind;
  stroke_.shape = options.shape;
  stroke_.style = options.style;
  stroke_.space = options.space;
  stroke_.view_u = options.view_u;
  stroke_.view_v = options.view_v;
  stroke_.view_w = options.view_w;
  stroke_.radius = options.radius;
  stroke_.blend = options.blend;
  stroke_.path.clear();
  stroke_.normals.clear();
  stroke_.path.push_back(offset_point(surface_point, normal));
  stroke_.normals.push_back(normalize(normal));
  rejected_ = 0;
  active_ = true;
}

bool StrokeBuilder::add(const Vec3& surface_point, const Vec3& normal) {
  if (!active_) return false;
  if (stroke_.path.size() >= options_.max_points) { ++rejected_; return false; }
  const Vec3 candidate = offset_point(surface_point, normal);
  if (length(candidate - stroke_.path.back()) < spacing()) { ++rejected_; return false; }
  stroke_.path.push_back(candidate);
  stroke_.normals.push_back(normalize(normal));
  return true;
}

Stroke StrokeBuilder::finish() {
  active_ = false;
  return stroke_;
}

void StrokeBuilder::cancel() {
  active_ = false;
  stroke_ = Stroke{};
  rejected_ = 0;
}

}  // namespace printsdf
