#pragma once

#include <string>
#include <vector>

#include "printsdf/analysis.h"
#include "printsdf/mesh.h"

namespace printsdf {

enum class HeatmapMetric {
  kThicknessMedial,  // 2 * max|f| along the inward normal
  kThicknessNormal,  // first exit along -n
  kThicknessExit,    // minimum first exit over all sampled directions
  kOverhang,         // angle(normal, build_direction) in degrees
  kMaterial,         // material id
};

struct HeatmapOptions {
  HeatmapMetric metric = HeatmapMetric::kThicknessMedial;
  AnalysisOptions analysis;
  float thin_threshold = 0.0f;  // model units; 0 disables hard pass/fail colouring
  int width = 800;
  int height = 600;
};

struct HeatmapVertex {
  SurfaceAttributes attributes;
  float value = 0.0f;    // metric value in model units / degrees / id
  float color_t = 0.0f;  // normalized ramp position, used for per-face OBJ colours
  bool known = false;
  Vec3 color{0.55f, 0.55f, 0.58f};
};

struct HeatmapSummary {
  int vertices = 0;
  int triangles = 0;
  int known = 0;
  int unknown = 0;
  float min_value = 0.0f;
  float median_value = 0.0f;
  float max_value = 0.0f;
  float mean_coverage = 0.0f;
  float total_area = 0.0f;
  float known_area = 0.0f;
  float below_threshold_area = 0.0f;  // thin area, or support-candidate area in overhang mode
};

const char* heatmap_metric_name(HeatmapMetric metric);

std::vector<HeatmapVertex> evaluate_mesh_heatmap(const SdfNode& node, const Mesh& mesh,
                                                 const HeatmapOptions& options);

HeatmapSummary summarise_heatmap(const Mesh& mesh, const std::vector<HeatmapVertex>& vertices,
                                 const HeatmapOptions& options);

// Writes <prefix>.ply, <prefix>.obj, <prefix>.mtl, <prefix>.bmp, <prefix>.csv,
// <prefix>_summary.txt and <prefix>.html. Creates the parent directory if needed.
bool write_heatmap_bundle(const std::string& prefix, const Mesh& mesh,
                          const std::vector<HeatmapVertex>& vertices,
                          const HeatmapSummary& summary, const HeatmapOptions& options);

// The per-vertex attribute table on its own (same columns as <prefix>.csv in the bundle).
// Exposed so the neural dataset writer can emit exactly the format part 1 defined instead of
// keeping a second copy of this header in sync by hand.
bool write_heatmap_csv(const std::string& path, const Mesh& mesh,
                       const std::vector<HeatmapVertex>& vertices,
                       const HeatmapOptions& options);

}  // namespace printsdf
