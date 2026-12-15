#include "printsdf/opening.h"

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <vector>

namespace printsdf {

namespace {

// 1-D squared Euclidean distance transform with non-uniform sample positions xs:
//   out[i] = min_j ( (xs[i] - xs[j])^2 + in[j] )
// Parabolic lower-envelope algorithm (Felzenszwalb & Huttenlocher).
void edt_1d(std::vector<double>& out, const std::vector<double>& in,
            const std::vector<double>& xs) {
  const int n = static_cast<int>(xs.size());
  if (n == 0) return;
  out.resize(n);
  const double INF = 1e30;
  std::vector<int> v(n);
  std::vector<double> z(n + 1);
  int k = 0;
  v[0] = 0;
  z[0] = -INF;
  z[1] = INF;
  for (int q = 1; q < n; ++q) {
    double denom = 2.0 * xs[q] - 2.0 * xs[v[k]];
    if (denom == 0.0) denom = 1e-30;
    double s = ((in[q] + xs[q] * xs[q]) - (in[v[k]] + xs[v[k]] * xs[v[k]])) / denom;
    while (k > 0 && s <= z[k]) {
      --k;
      denom = 2.0 * xs[q] - 2.0 * xs[v[k]];
      if (denom == 0.0) denom = 1e-30;
      s = ((in[q] + xs[q] * xs[q]) - (in[v[k]] + xs[v[k]] * xs[v[k]])) / denom;
    }
    ++k;
    v[k] = q;
    z[k] = s;
    z[k + 1] = INF;
  }
  k = 0;
  for (int q = 0; q < n; ++q) {
    while (z[k + 1] < xs[q]) ++k;
    const double dx = xs[q] - xs[v[k]];
    out[q] = dx * dx + in[v[k]];
  }
}

inline size_t gid3(int n, int x, int y, int z) {
  return ((static_cast<size_t>(z) * n + y) * n + x);
}

// Separable 3-D squared distance transform over an n*n*n grid with anisotropic voxel size.
void edt_3d(std::vector<double>& dist, int n, const std::vector<double>& xs,
            const std::vector<double>& ys, const std::vector<double>& zs) {
  std::vector<double> line(n), out(n);
  for (int x = 0; x < n; ++x)
    for (int y = 0; y < n; ++y) {
      for (int k = 0; k < n; ++k) line[k] = dist[gid3(n, x, y, k)];
      edt_1d(out, line, zs);
      for (int k = 0; k < n; ++k) dist[gid3(n, x, y, k)] = out[k];
    }
  for (int x = 0; x < n; ++x)
    for (int z = 0; z < n; ++z) {
      for (int k = 0; k < n; ++k) line[k] = dist[gid3(n, x, k, z)];
      edt_1d(out, line, ys);
      for (int k = 0; k < n; ++k) dist[gid3(n, x, k, z)] = out[k];
    }
  for (int y = 0; y < n; ++y)
    for (int z = 0; z < n; ++z) {
      for (int k = 0; k < n; ++k) line[k] = dist[gid3(n, k, y, z)];
      edt_1d(out, line, xs);
      for (int k = 0; k < n; ++k) dist[gid3(n, k, y, z)] = out[k];
    }
}

}  // namespace

OpeningVolumeResult opening_volume(const SdfNode& node, const Aabb& box, float radius,
                                   const OpeningVolumeOptions& opt) {
  OpeningVolumeResult r;
  r.radius = radius;
  r.resolution = opt.resolution;
  const int n = opt.resolution;
  if (n < 2 || radius <= 0.0f) return r;

  const Vec3 lo = box.lo;
  const Vec3 span = box.hi - box.lo;
  const double sx = static_cast<double>(span.x) / n;
  const double sy = static_cast<double>(span.y) / n;
  const double sz = static_cast<double>(span.z) / n;
  const double cell_vol = sx * sy * sz;

  std::vector<double> xs(n), ys(n), zs(n);
  for (int i = 0; i < n; ++i) {
    xs[i] = lo.x + (i + 0.5) * sx;
    ys[i] = lo.y + (i + 0.5) * sy;
    zs[i] = lo.z + (i + 0.5) * sz;
  }

  const size_t N = static_cast<size_t>(n) * n * n;
  const double INF = 1e30;
  std::vector<double> dist(N, INF);
  std::vector<unsigned char> inside(N, 0);
  long long eroded = 0;

  for (int z = 0; z < n; ++z)
    for (int y = 0; y < n; ++y)
      for (int x = 0; x < n; ++x) {
        const Vec3 p(static_cast<float>(xs[x]), static_cast<float>(ys[y]), static_cast<float>(zs[z]));
        const float f = node.eval(p);
        const size_t i = gid3(n, x, y, z);
        if (f < 0.0f) inside[i] = 1;
        if (f <= -radius) {
          dist[i] = 0.0;
          ++eroded;
        }
      }

  r.eroded_set_empty = (eroded == 0);
  const double r2 = static_cast<double>(radius) * radius;
  if (!r.eroded_set_empty) edt_3d(dist, n, xs, ys, zs);

  long long opened = 0;
  for (size_t i = 0; i < N; ++i) {
    if (inside[i] && dist[i] <= r2) ++opened;
  }

  long long inside_count = 0;
  for (size_t i = 0; i < N; ++i)
    if (inside[i]) ++inside_count;

  const double orig = static_cast<double>(inside_count) * cell_vol;
  const double open = static_cast<double>(opened) * cell_vol;
  r.original_volume = static_cast<float>(orig);
  r.opened_volume = static_cast<float>(open);
  r.removed_volume = static_cast<float>(orig - open);
  r.removed_fraction = orig > 0.0 ? static_cast<float>((orig - open) / orig) : 0.0f;
  return r;
}

bool write_opening_sweep(const std::string& prefix,
                         const std::vector<OpeningVolumeResult>& results,
                         const OpeningVolumeOptions& opt) {
  const std::filesystem::path parent = std::filesystem::path(prefix).parent_path();
  if (!parent.empty()) {
    std::error_code ec;
    std::filesystem::create_directories(parent, ec);
  }

  std::ofstream csv(prefix + "_opening.csv");
  if (!csv) return false;
  csv.precision(9);
  csv << "radius,original_volume,opened_volume,removed_volume,removed_fraction,eroded_empty\n";
  for (const auto& r : results) {
    csv << r.radius << ',' << r.original_volume << ',' << r.opened_volume << ','
        << r.removed_volume << ',' << r.removed_fraction << ','
        << (r.eroded_set_empty ? 1 : 0) << '\n';
  }
  const bool ok_csv = static_cast<bool>(csv);
  csv.close();

  std::ofstream txt(prefix + "_opening.txt");
  if (!txt) return false;
  txt.precision(9);
  txt << "PrintSDF opening-volume sweep (erode -> dilate by a ball of radius r)\n";
  txt << "resolution " << opt.resolution << "^3, " << results.size() << " radii\n";
  txt << "radius  original   opened     removed    removed_frac  eroded_empty\n";
  for (const auto& r : results) {
    char buf[160];
    std::snprintf(buf, sizeof(buf), "%6.3f  %10.6f %10.6f %10.6f  %12.4f  %s\n", r.radius,
                  r.original_volume, r.opened_volume, r.removed_volume, r.removed_fraction,
                  r.eroded_set_empty ? "yes" : "no");
    txt << buf;
  }
  return ok_csv && static_cast<bool>(txt);
}

}  // namespace printsdf
