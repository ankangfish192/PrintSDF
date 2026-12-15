#pragma once

#include <vector>

#include "printsdf/sdf.h"

namespace printsdf {

// Morphological opening of the solid by a ball of the given radius: erode by r, then dilate
// by r. This removes features thinner than the structuring element (protrusions, thin walls,
// small bridges) while leaving thick regions intact. The result is the volume budget P4 needs
// when it picks a repair radius.
//
// Sampling is grid-based and exact up to the grid: the eroded set {f <= -r} is distance-
// transformed, and a cell is in the opened set when its Euclidean distance to that set is <= r
// (and it was inside the original solid, so opening stays a subset of the input).
struct OpeningVolumeOptions {
  int resolution = 64;
  float unit_to_mm = 1.0f;  // reporting only
};

struct OpeningVolumeResult {
  float radius = 0.0f;
  int resolution = 0;
  float original_volume = 0.0f;  // V(f < 0), grid estimate
  float opened_volume = 0.0f;    // V(open_r(S))
  float removed_volume = 0.0f;   // original - opened
  float removed_fraction = 0.0f; // removed / original (0..1)
  bool eroded_set_empty = false; // r is too large -> everything is removed
};

OpeningVolumeResult opening_volume(const SdfNode& node, const Aabb& box, float radius,
                                  const OpeningVolumeOptions& options = {});

// Writes <prefix>_opening.csv (one row per radius) and <prefix>_opening.txt (summary table).
bool write_opening_sweep(const std::string& prefix,
                         const std::vector<OpeningVolumeResult>& results,
                         const OpeningVolumeOptions& options);

}  // namespace printsdf
