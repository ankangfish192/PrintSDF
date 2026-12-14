#pragma once

#include <cstddef>
#include <string>

#include "printsdf/analysis.h"
#include "printsdf/sdf.h"

namespace printsdf {

// One training sample source = one scene. Surface rows carry every attribute part 1 records
// (distance, material/source, normal, thickness, overhang, feature radius); volume rows carry
// the signed distance at arbitrary points so a network can learn f(p) itself.
//
// Both tables are deterministic for a given `seed`, and the surface table keeps the exact
// column set of `heatmap <prefix> ...`, so existing analysis code and the neural loader agree
// by construction.
struct DatasetOptions {
  int resolution = 96;               // surface mesh / attribute resolution
  std::size_t uniform_samples = 100000;   // uniform points in the scene AABB
  std::size_t near_surface_samples = 60000;  // half exactly on the mesh, half offset along n
  unsigned int seed = 1;
  float near_surface_sigma = 0.06f;  // normal offset std, model units
  float near_surface_clamp = 0.30f;  // hard cap on the offset
  AnalysisOptions analysis;          // thickness / overhang probe settings
};

struct DatasetResult {
  std::size_t surface_vertices = 0;
  std::size_t volume_points = 0;
  std::size_t triangles = 0;
  std::size_t known_thickness = 0;
  std::size_t known_overhang = 0;
  float mean_thickness = 0.0f;
  double mesh_ms = 0.0;
  double surface_ms = 0.0;
  double volume_ms = 0.0;
  double write_ms = 0.0;
};

// Writes <prefix>_surface.csv, <prefix>_volume.csv, <prefix>_mesh.obj and <prefix>_dataset.json.
// The caller writes <prefix>_scene.json, because it owns the SceneParams. Creates the parent
// directory if needed.
bool write_dataset(const std::string& prefix, const SdfNode& node, const Aabb& bounds,
                   const std::string& scene_label, const DatasetOptions& options,
                   DatasetResult* result);

}  // namespace printsdf
