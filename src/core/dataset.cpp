#include "printsdf/dataset.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <random>
#include <sstream>

#include "printsdf/heatmap.h"
#include "printsdf/mesh.h"
#include "printsdf/mesh_io.h"

namespace printsdf {
namespace {

using Clock = std::chrono::steady_clock;

double elapsed_ms(Clock::time_point a, Clock::time_point b) {
  return std::chrono::duration<double, std::milli>(b - a).count();
}

void ensure_parent(const std::string& path) {
  const std::filesystem::path parent = std::filesystem::path(path).parent_path();
  if (!parent.empty()) {
    std::error_code ec;
    std::filesystem::create_directories(parent, ec);
  }
}

float uniform(std::mt19937& rng, float lo, float hi) {
  std::uniform_real_distribution<float> d(lo, hi);
  return d(rng);
}

}  // namespace

bool write_dataset(const std::string& prefix, const SdfNode& node, const Aabb& bounds,
                   const std::string& scene_label, const DatasetOptions& options,
                   DatasetResult* result) {
  DatasetResult stats;
  ensure_parent(prefix + "_surface.csv");

  // ---- surface mesh + the part-1 attribute table -------------------------------------------
  const Clock::time_point t0 = Clock::now();
  const Mesh mesh = surface_nets(node, bounds, options.resolution);
  if (mesh.triangles.empty()) return false;
  const Clock::time_point t1 = Clock::now();

  HeatmapOptions heatmap;
  heatmap.metric = HeatmapMetric::kThicknessNormal;
  heatmap.analysis = options.analysis;
  const std::vector<HeatmapVertex> vertices = evaluate_mesh_heatmap(node, mesh, heatmap);
  const Clock::time_point t2 = Clock::now();

  stats.surface_vertices = vertices.size();
  stats.triangles = mesh.triangle_count();
  double thickness_sum = 0.0;
  for (const HeatmapVertex& v : vertices) {
    if (v.attributes.thickness.normal_resolved) {
      ++stats.known_thickness;
      thickness_sum += v.attributes.thickness.normal_exit;
    }
    if (v.attributes.overhang_deg >= 0.0f) ++stats.known_overhang;
  }
  if (stats.known_thickness > 0) {
    stats.mean_thickness = static_cast<float>(thickness_sum / static_cast<double>(stats.known_thickness));
  }

  const bool csv_ok = write_heatmap_csv(prefix + "_surface.csv", mesh, vertices, heatmap);
  const bool mesh_ok = write_obj(prefix + "_mesh.obj", mesh);

  // ---- volume samples: uniform + on-surface + near-surface ---------------------------------
  const Clock::time_point t3 = Clock::now();
  std::mt19937 rng(options.seed);
  // Sample well past the AABB: marching cubes evaluates a grid padded beyond the surface, and
  // the network must have seen the sign there or it grows spurious sheets that open the mesh.
  const float pad = 0.30f * std::max({bounds.hi.x - bounds.lo.x, bounds.hi.y - bounds.lo.y,
                                      bounds.hi.z - bounds.lo.z});
  const Aabb box = bounds.expanded(pad);
  std::vector<Vec3> points;
  points.reserve(options.uniform_samples + options.near_surface_samples);

  for (std::size_t i = 0; i < options.uniform_samples; ++i) {
    points.push_back(Vec3(uniform(rng, box.lo.x, box.hi.x), uniform(rng, box.lo.y, box.hi.y),
                          uniform(rng, box.lo.z, box.hi.z)));
  }

  const std::size_t half_near = options.near_surface_samples / 2;
  if (vertices.empty()) return false;
  std::uniform_int_distribution<std::size_t> pick(0, vertices.size() - 1);
  std::normal_distribution<float> gauss(0.0f, options.near_surface_sigma);
  for (std::size_t i = 0; i < options.near_surface_samples; ++i) {
    const HeatmapVertex& v = vertices[pick(rng)];
    float offset = 0.0f;
    if (i >= half_near) {
      offset = std::clamp(gauss(rng), -options.near_surface_clamp, options.near_surface_clamp);
    }
    points.push_back(v.attributes.position + v.attributes.normal * offset);
  }

  std::ostringstream volume;
  volume << "x,y,z,distance\n";
  volume << std::fixed << std::setprecision(6);
  for (const Vec3& p : points) {
    volume << p.x << ',' << p.y << ',' << p.z << ',' << node.eval(p) << '\n';
  }
  const Clock::time_point t4 = Clock::now();

  {
    std::ofstream out(prefix + "_volume.csv");
    if (!out) return false;
    out << volume.str();
  }
  stats.volume_points = points.size();

  {
    std::ofstream meta(prefix + "_dataset.json");
    if (!meta) return false;
    std::string label = scene_label;
    for (char& c : label) {
      if (c == '"' || c == '\\') c = ' ';
    }
    meta << std::fixed << std::setprecision(6);
    meta << "{\n";
    meta << "  \"format\": \"printsdf-neural-dataset/1\",\n";
    meta << "  \"scene_label\": \"" << label.substr(0, 120) << "\",\n";
    meta << "  \"resolution\": " << options.resolution << ",\n";
    meta << "  \"seed\": " << options.seed << ",\n";
    meta << "  \"bounds\": {\"lo\": [" << bounds.lo.x << ", " << bounds.lo.y << ", "
         << bounds.lo.z << "], \"hi\": [" << bounds.hi.x << ", " << bounds.hi.y << ", "
         << bounds.hi.z << "]},\n";
    meta << "  \"surface_vertices\": " << stats.surface_vertices << ",\n";
    meta << "  \"triangles\": " << stats.triangles << ",\n";
    meta << "  \"volume_points\": " << stats.volume_points << ",\n";
    meta << "  \"known_thickness\": " << stats.known_thickness << ",\n";
    meta << "  \"mean_thickness\": " << stats.mean_thickness << ",\n";
    meta << "  \"unit_to_mm\": " << options.analysis.unit_to_mm << ",\n";
    meta << "  \"timings_ms\": {\"mesh\": " << elapsed_ms(t0, t1) << ", \"surface\": "
         << elapsed_ms(t1, t2) << ", \"volume\": " << elapsed_ms(t3, t4) << "}\n";
    meta << "}\n";
  }
  const Clock::time_point t5 = Clock::now();
  stats.mesh_ms = elapsed_ms(t0, t1);
  stats.surface_ms = elapsed_ms(t1, t2);
  stats.volume_ms = elapsed_ms(t3, t4);
  stats.write_ms = elapsed_ms(t4, t5);
  if (result) *result = stats;
  return csv_ok && mesh_ok;
}

}  // namespace printsdf
