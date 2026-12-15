#pragma once

#include "printsdf/sdf.h"

namespace printsdf {

// Outcome of a thickness probe. Unknown is a first-class value: a failed direction is never
// silently averaged as zero.
enum class ProbeStatus {
  kOk,        // every tested direction exited the solid
  kAmbiguous, // some directions exited, some did not
  kNoExit,    // no direction exited within max_thickness
  kMaxSteps,  // at least one direction hit the step budget
};

struct ThicknessRecord {
  // First exit along the inward normal. This is the directional chord used by the proposal.
  float normal_exit = 0.0f;
  bool normal_resolved = false;

  // Minimum first exit over all sampled directions. Conservative, can be shorter than the
  // normal chord on convex solids because tilted rays cut a corner.
  float min_exit = 0.0f;

  // 2 * max|f| along the inward normal: the cheap medial estimate used by the group brief.
  float medial_2f = 0.0f;

  int tested = 0;
  int resolved = 0;
  float coverage = 0.0f;  // resolved / tested
  ProbeStatus status = ProbeStatus::kMaxSteps;
};

struct AnalysisOptions {
  Vec3 build_direction{0.0f, 1.0f, 0.0f};
  float overhang_threshold_deg = 45.0f;  // candidate when angle > 90 + threshold
  float max_thickness = 4.0f;            // stop marching after this distance
  float surface_epsilon = 1e-3f;         // start just inside the surface
  float tilt_deg = 30.0f;                // tilt of the extra thickness directions
  int thickness_directions = 5;          // inward normal + 4 tilted rays
  int max_steps = 128;
  float unit_to_mm = 1.0f;               // for reporting only
};

struct SurfaceAttributes {
  Vec3 position;
  Vec3 normal{0.0f, 1.0f, 0.0f};
  float distance = 0.0f;  // residual at the refined point, useful as a quality check
  int material = -1;
  int source = -1;
  ThicknessRecord thickness;
  float overhang_deg = 0.0f;  // angle(normal, build_direction), 0 = up-facing, 180 = down-facing
  bool overhang_candidate = false;
  float local_feature_radius = 0.0f;  // max|f| along the inward normal
};

// Refines p to the surface, then records ownership, normal, thickness and overhang. The input
// may be near the surface; it does not need to be exactly on it.
SurfaceAttributes analyse_surface(const SdfNode& node, const Vec3& p,
                                  const AnalysisOptions& options = AnalysisOptions{});

const char* probe_status_name(ProbeStatus status);

}  // namespace printsdf
