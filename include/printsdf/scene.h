#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "printsdf/sdf.h"

namespace printsdf {

enum class Preset {
  kSphere = 0,
  kBox,
  kDumbbell,
  kCup,
  kThinShell,
  kBridge,
  kCount
};

const char* preset_name(Preset preset);
NodePtr build_preset(Preset preset);
Aabb preset_bounds(Preset preset);

// Brush cross-section. A ball is just the circular case: everything is swept along the stroke path.
enum class BrushShape {
  kBall = 0,   // capsule chain (round)
  kBox,        // oriented cubes -> square rod
  kPlate,      // flat oriented slab -> chisel / ribbon
  kRod,        // thin square rod -> fine grooves
  kCone,       // tapered round cone chain -> horn / spike
  kPill,       // round 2D footprint extruded along an axis -> decal (view-space brush)
  kCount
};

const char* brush_shape_name(BrushShape shape);

// How the brush combines with the model.
enum class BrushStyle {
  kBoolean = 0,  // smooth union / smooth subtraction
  kClayLinear,   // inflate with a linear falloff (the original clay)
  kClayDome,     // inflate with a dome profile: a rounded pile
  kClayPlateau,  // flat-topped pile with a linear skirt
  kClaySpike,    // concentrated spike
  kCount
};

const char* brush_style_name(BrushStyle style);

// Where the brush cross-section is oriented.
enum class BrushSpace {
  kSurface = 0,  // follow the surface normal (3D sculpting)
  kView,         // follow the camera (screen-space / decal, relief)
  kCount
};

const char* brush_space_name(BrushSpace space);

struct Stroke {
  int kind = 0;                 // 0 add, 1 carve
  int shape = 0;                // BrushShape
  int style = 0;                // BrushStyle
  int space = 0;                // BrushSpace
  float radius = 0.12f;
  float blend = 0.05f;
  std::vector<Vec3> path;       // >= 1 point; consecutive points become segments
  std::vector<Vec3> normals;    // per-point surface normals (orientation in surface space)
  // Camera basis captured when the stroke started (used when space == kView).
  Vec3 view_u{1, 0, 0};
  Vec3 view_v{0, 1, 0};
  Vec3 view_w{0, 0, 1};
};

// Mirror a stroke across the YZ plane (x -> -x). Used by the symmetry mode.
Stroke mirror_x(const Stroke& stroke);

struct SceneParams {
  int preset = 0;
  int mode = 1;
  float sphere_radius = 0.52f;
  float box_half = 0.70f;
  float box_height = 0.16f;
  float blend_k = 0.20f;
  float twist = 0.0f;
  int symmetry = 0;             // 1 = every committed stroke is mirrored across x = 0
  std::vector<Stroke> strokes;
  std::string import_path;      // non-empty: imported mesh (OBJ/STL) replaces the base

  std::size_t add_count() const;
  std::size_t carve_count() const;
  std::size_t segment_count() const;
  std::size_t clay_count() const;
};

NodePtr build_base(const SceneParams& params);
NodePtr build_stroke_node(const Stroke& stroke);
NodePtr build_scene(const SceneParams& params);
Aabb scene_bounds(const SceneParams& params);

std::string scene_to_json(const SceneParams& params);
bool scene_from_json(const std::string& text, SceneParams* params);

bool save_scene(const std::string& path, const SceneParams& params);
bool load_scene(const std::string& path, SceneParams* params);

}  // namespace printsdf
