#include "printsdf/feature_histogram.h"

#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace printsdf {

namespace {

void ensure_parent_dir(const std::string& prefix) {
  const std::filesystem::path parent = std::filesystem::path(prefix).parent_path();
  if (!parent.empty()) {
    std::error_code ec;
    std::filesystem::create_directories(parent, ec);
  }
}

}  // namespace

FeatureHistogram sample_feature_histogram(const SdfNode& node, const Aabb& box,
                                         const FeatureHistogramOptions& opt) {
  FeatureHistogram h;
  h.resolution = opt.resolution;
  h.bins = opt.bins;
  const float maxf = opt.max_feature > 0.0f ? opt.max_feature : 1.0f;
  h.bin_width = maxf / static_cast<float>(opt.bins > 0 ? opt.bins : 1);
  h.counts.assign(opt.bins, 0);
  h.volume_fraction.assign(opt.bins, 0.0f);

  const Vec3 lo = box.lo;
  const Vec3 span = box.hi - box.lo;
  h.sampled_volume = span.x * span.y * span.z;

  const int n = opt.resolution;
  if (n < 2) return h;

  double sum_feature = 0.0;
  float minf = maxf;
  float maxf_obs = 0.0f;
  long long total = 0;
  long long inside = 0;

  for (int z = 0; z < n; ++z) {
    for (int y = 0; y < n; ++y) {
      for (int x = 0; x < n; ++x) {
        const Vec3 p(lo.x + span.x * (static_cast<float>(x) + 0.5f) / static_cast<float>(n),
                     lo.y + span.y * (static_cast<float>(y) + 0.5f) / static_cast<float>(n),
                     lo.z + span.z * (static_cast<float>(z) + 0.5f) / static_cast<float>(n));
        ++total;
        const float f = node.eval(p);
        if (f >= 0.0f) continue;
        ++inside;
        const float feature = -2.0f * f;  // 2 * |f|
        if (feature > maxf_obs) maxf_obs = feature;
        if (feature < minf) minf = feature;
        sum_feature += feature;
        int bin = static_cast<int>(feature / h.bin_width);
        if (bin < 0) bin = 0;
        if (bin >= opt.bins) bin = opt.bins - 1;
        ++h.counts[bin];
      }
    }
  }

  h.total_samples = total;
  h.inside_samples = inside;
  h.inside_fraction = total > 0 ? static_cast<float>(inside) / static_cast<float>(total) : 0.0f;
  h.solid_volume = h.sampled_volume * h.inside_fraction;
  h.min_feature = inside > 0 ? minf : 0.0f;
  h.max_feature = maxf_obs;
  h.mean_feature = inside > 0 ? static_cast<float>(sum_feature / static_cast<double>(inside)) : 0.0f;
  for (int i = 0; i < opt.bins; ++i) {
    h.volume_fraction[i] =
        inside > 0 ? static_cast<float>(h.counts[i]) / static_cast<float>(inside) : 0.0f;
  }
  return h;
}

float feature_fraction_below(const FeatureHistogram& h, float threshold) {
  if (h.inside_samples <= 0 || h.bins <= 0 || h.bin_width <= 0.0f) return 0.0f;
  long long acc = 0;
  for (int i = 0; i < h.bins; ++i) {
    const float hi = static_cast<float>(i + 1) * h.bin_width;
    if (hi <= threshold) {
      acc += h.counts[i];
    } else {
      const float lo = static_cast<float>(i) * h.bin_width;
      if (threshold > lo) {
        const float frac = (threshold - lo) / h.bin_width;
        acc += static_cast<long long>(frac * static_cast<float>(h.counts[i]) + 0.5f);
      }
      break;
    }
  }
  return static_cast<float>(acc) / static_cast<float>(h.inside_samples);
}

bool write_feature_histogram(const std::string& prefix, const FeatureHistogram& h,
                             const FeatureHistogramOptions& opt) {
  ensure_parent_dir(prefix);

  std::ofstream csv(prefix + "_histogram.csv");
  if (!csv) return false;
  csv.precision(9);
  csv << "bin,feature_low,feature_high,feature_low_mm,feature_high_mm,count,volume_fraction\n";
  for (int i = 0; i < h.bins; ++i) {
    const float lo = static_cast<float>(i) * h.bin_width;
    const float hi = lo + h.bin_width;
    csv << i << ',' << lo << ',' << hi << ',' << lo * opt.unit_to_mm << ',' << hi * opt.unit_to_mm
        << ',' << h.counts[i] << ',' << h.volume_fraction[i] << '\n';
  }
  const bool ok_csv = static_cast<bool>(csv);
  csv.close();

  std::ofstream txt(prefix + "_histogram.txt");
  if (!txt) return false;
  txt.precision(9);
  txt << "PrintSDF feature-size histogram (2 * |f| over the interior)\n";
  txt << "resolution      : " << h.resolution << "^3\n";
  txt << "bins            : " << h.bins << "  (bin width " << h.bin_width
      << " model units)\n";
  txt << "unit            : 1 model unit = " << opt.unit_to_mm << " mm\n";
  txt << "total samples   : " << h.total_samples << '\n';
  txt << "inside samples  : " << h.inside_samples << "  (" << h.inside_fraction * 100.0f
      << "% of grid)\n";
  txt << "sampled volume  : " << h.sampled_volume << " (aabb)\n";
  txt << "solid volume    : " << h.solid_volume << " (aabb * inside fraction)\n";
  txt << "feature min     : " << h.min_feature << '\n';
  txt << "feature mean    : " << h.mean_feature << '\n';
  txt << "feature max     : " << h.max_feature << "  (clamped at " << opt.max_feature << ")\n";
  txt << "fraction below  :\n";
  for (float t : {0.05f, 0.10f, 0.20f, 0.50f, 1.00f}) {
    txt << "  < " << t << " (" << t * opt.unit_to_mm << " mm): "
        << feature_fraction_below(h, t) * 100.0f << "% of interior\n";
  }
  return ok_csv && static_cast<bool>(txt);
}

}  // namespace printsdf
