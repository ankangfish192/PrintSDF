#pragma once

#include <string>
#include <vector>

#include "printsdf/sdf.h"

namespace printsdf {

// Whole-volume feature-size histogram: samples 2 * |f(p)| over the interior of the field.
// This is the body-domain counterpart of the surface medial_2f probe. It answers "how thin
// are the features in this model, and how much volume sits below a given thickness", which is
// what the opening/repair step (P4) needs to pick a radius.
struct FeatureHistogramOptions {
  int resolution = 64;        // grid samples per axis over the sampling box
  float max_feature = 4.0f;   // histogram upper bound; larger values clamp to the last bin
  int bins = 40;
  float unit_to_mm = 1.0f;    // for reporting only
};

struct FeatureHistogram {
  int bins = 0;
  float bin_width = 0.0f;          // model units
  std::vector<long long> counts;   // per bin, interior samples with 2|f| in [lo, hi)
  std::vector<float> volume_fraction;  // counts / total interior samples
  long long total_samples = 0;     // grid points inside the aabb
  long long inside_samples = 0;    // grid points with f < 0
  float min_feature = 0.0f;        // observed 2|f| inside (0 at the boundary)
  float max_feature = 0.0f;
  float mean_feature = 0.0f;       // volume-mean of 2|f| over the interior
  float inside_fraction = 0.0f;    // inside_samples / total_samples
  float sampled_volume = 0.0f;     // aabb volume
  float solid_volume = 0.0f;       // aabb volume * inside_fraction (Monte-Carlo estimate)
  int resolution = 0;
};

FeatureHistogram sample_feature_histogram(const SdfNode& node, const Aabb& box,
                                         const FeatureHistogramOptions& options = {});

// Writes <prefix>_histogram.csv (one row per bin) and <prefix>_histogram.txt (summary).
bool write_feature_histogram(const std::string& prefix, const FeatureHistogram& hist,
                             const FeatureHistogramOptions& options);

// Fraction of the sampled interior whose 2|f| is strictly below threshold (model units).
// Convenience for picking an opening radius / thin-feature budget.
float feature_fraction_below(const FeatureHistogram& hist, float threshold);

}  // namespace printsdf
