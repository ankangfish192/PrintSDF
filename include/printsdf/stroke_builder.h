#pragma once

#include <cstddef>

#include "printsdf/scene.h"

namespace printsdf {

struct StrokeBuildOptions {
  int kind = 0;                 // 0 add, 1 carve
  int shape = 0;                // BrushShape
  int style = 0;                // BrushStyle
  int space = 0;                // BrushSpace (0 surface, 1 view)
  Vec3 view_u{1, 0, 0};         // camera basis, used when space == 1
  Vec3 view_v{0, 1, 0};
  Vec3 view_w{0, 0, 1};
  float radius = 0.14f;
  float blend = 0.06f;
  float spacing_factor = 0.0f;  // 0 = pick automatically from the shape
  std::size_t max_points = 96;
};

// Turns a drag (a sequence of surface hits) into ONE stroke with a sampled path and normals.
// Kept in the core library so the spacing / one-object-per-drag behaviour is testable
// without a window.
class StrokeBuilder {
 public:
  void begin(const Vec3& surface_point, const Vec3& normal, const StrokeBuildOptions& options);
  bool add(const Vec3& surface_point, const Vec3& normal);   // true if a new point was accepted
  Stroke finish();
  void cancel();

  bool active() const { return active_; }
  const Stroke& stroke() const { return stroke_; }
  std::size_t rejected() const { return rejected_; }
  float spacing() const;

 private:
  Vec3 offset_point(const Vec3& p, const Vec3& n) const;

  Stroke stroke_;
  StrokeBuildOptions options_;
  bool active_ = false;
  std::size_t rejected_ = 0;
};

}  // namespace printsdf
