#pragma once
#include "printsdf/sdf.h"
namespace printsdf {
enum class Mode { Normal, Thickness, Overhang };
struct HeatOptions {
  Mode mode = Mode::Normal;
  float thin = .06f, angle = 45;
};
enum class Quality : unsigned char { Miss, Valid, Degenerate, Outside, NoExit, Limit, Invalid };
struct Sample {
  float value = 0;
  Quality status = Quality::Miss;
  bool known() const { return status == Quality::Valid; }
};
Sample probe(const SdfNode&, Vec3 p, Vec3 n, HeatOptions, bool quick);
inline bool risky(Sample s, HeatOptions o) {
  return s.known() && ((o.mode == Mode::Thickness && s.value < o.thin) ||
                       (o.mode == Mode::Overhang && s.value > 90 + o.angle));
}
}  // namespace printsdf