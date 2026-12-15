// Command-line front end: render, evaluate, save/load, export, preset gallery, selftest.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>
#include <cstddef>
#include <memory>

#include "printsdf/analysis.h"
#include "printsdf/dataset.h"
#include "printsdf/feature_histogram.h"
#include "printsdf/opening.h"
#include "printsdf/heatmap.h"
#include "printsdf/report.h"
#include "printsdf/json.h"
#include "printsdf/mesh.h"
#include "printsdf/mesh_io.h"
#include "printsdf/ops.h"
#include "printsdf/primitives.h"
#include "printsdf/stroke_builder.h"
#include "printsdf/scene.h"
#include "render/cpu_renderer.h"

using namespace printsdf;

namespace {

struct ExportReport {
  bool ok = false;
  bool closed = false;
  int components = 0;
  int boundary_edges = 0;
  int nonmanifold_edges = 0;
  std::size_t vertices = 0;
  std::size_t triangles = 0;
  float volume = 0.0f;
};

ExportReport export_scene(const std::string& path, int resolution, const SceneParams& params) {
  ExportReport r;
  const auto scene = build_scene(params);
  const Aabb box = scene_bounds(params);
  const Mesh mesh = surface_nets(*scene, box, resolution);
  const MeshStats stats = analyse(mesh);
  r.vertices = mesh.vertex_count();
  r.triangles = mesh.triangle_count();
  r.boundary_edges = stats.boundary_edges;
  r.nonmanifold_edges = stats.nonmanifold_edges;
  r.components = stats.components;
  r.volume = stats.volume;
  r.closed = stats.closed;
  const std::string ext = path.size() > 4 ? path.substr(path.size() - 4) : "";
  r.ok = (ext == ".stl") ? write_stl(path, mesh) : write_obj(path, mesh);
  return r;
}

void usage() {
  std::printf(
      "PrintSDF CLI\n"
      "  printsdf_cli presets                         list the six showcase models\n"
      "  printsdf_cli demo [w h] [preset]             render to out.ppm (preset 0 = custom scene)\n"
      "  printsdf_cli eval <x> <y> <z> [preset]       print f, grad, K and the safe step\n"
      "  printsdf_cli attrs <x> <y> <z> [scene]       print f, material, source, grad and the safe step\n"
      "  printsdf_cli probe <x> <y> <z> [scene]       print surface attributes at the nearest surface point\n"
      "  printsdf_cli heatmap <prefix> [scene] [res] [metric] [thin]\n"
      "                                              metric: normal (default) | medial | exit | overhang | material\n"
      "                                              write a colour heatmap (ply/obj/bmp/csv/html)\n"
      "  printsdf_cli report <prefix> [scene] [res]   export-ready mesh report (txt + json)\n"
      "  printsdf_cli histogram <prefix> [scene] [res] [max]\n"
      "                                              volume histogram of 2|f| (csv + txt)\n"
      "  printsdf_cli opening <prefix> [scene] [res] [r r ...]\n"
      "                                              swept opening-volume curve (csv + txt)\n"
      "  printsdf_cli bundle <prefix> [scene] [res]   one-shot verification bundle\n"
      "                                              (report + histogram + opening + heatmap)\n"
      "  printsdf_cli dataset <prefix> <scene> [res] [uniform] [near] [seed]\n"
      "                                              neural training data: part-1 surface attributes\n"
      "                                              + signed-distance volume samples (scene = 0..6 or a .json)\n"
      "  printsdf_cli json [preset]                   dump a scene as JSON\n"
      "  printsdf_cli save <file.json> [preset]       save the editable scene\n"
      "  printsdf_cli load <file.json>                print the scene that was loaded\n"
      "  printsdf_cli export <out.obj|out.stl> [res] [scene]    mesh export + topology report\n"
      "  printsdf_cli sculpt-demo [out.obj] [res]     apply deterministic strokes and export\n"
      "  printsdf_cli stroke-sim [out.obj] [res]      one simulated drag -> one stroke, then export\n"
      "  printsdf_cli brush-shapes <prefix> [res]     one stroke with each brush shape (ball/box/plate/disc/cone)\n"
      "  printsdf_cli clay-demo <out.obj> [res]      boolean stroke vs clay stroke on the same path\n"
      "  printsdf_cli selftest                        round trip + six-model gallery + sculpting\n"
      "presets: 1 sphere | 2 box | 3 dumbbell | 4 cup | 5 thin shell | 6 bridge\n"
      "scene: a preset index, or a path to a saved scene.json (e.g. my_cup.json)\n");
}

SceneParams params_for(int preset) {
  SceneParams p;
  p.preset = preset;
  return p;
}

// A [scene] argument is either a preset index or the path of a saved scene.json; an empty
// argument falls back to `fallback_preset`. Returns false only when a .json failed to load.
bool scene_from_arg(const std::string& arg, int fallback_preset, SceneParams* out) {
  const bool is_json = arg.size() > 5 && arg.compare(arg.size() - 5, 5, ".json") == 0;
  if (is_json) return load_scene(arg, out);
  *out = params_for(arg.empty() ? fallback_preset : std::atoi(arg.c_str()));
  return true;
}

int do_presets() {
  for (int i = 0; i < static_cast<int>(Preset::kCount); ++i) {
    std::printf("  %d  %s\n", i + 1, preset_name(static_cast<Preset>(i)));
  }
  return 0;
}

int do_render(int w, int h, int preset) {
  RenderSettings settings;
  settings.width = w;
  settings.height = h;
  const auto scene = build_scene(params_for(preset));
  std::vector<unsigned char> rgb(static_cast<std::size_t>(3) * w * h, 0);
  RenderStats stats;
  render_cpu_threaded(*scene, Camera{}, settings, rgb.data(), &stats, 4);
  if (!write_ppm("out.ppm", w, h, rgb.data())) {
    std::fprintf(stderr, "cannot write out.ppm\n");
    return 1;
  }
  std::printf("wrote out.ppm (%dx%d, preset %d)\n", w, h, preset);
  return 0;
}

int do_export(const std::string& path, int resolution, const SceneParams& params,
              const std::string& label) {
  const ExportReport r = export_scene(path, resolution, params);
  std::printf("export %s (scene %s): %s\n", path.c_str(), label.c_str(), r.ok ? "ok" : "FAILED");
  std::printf("  resolution   : %d^3\n  vertices     : %zu\n  triangles    : %zu\n", resolution,
              r.vertices, r.triangles);
  std::printf("  edges        : boundary %d, non-manifold %d\n", r.boundary_edges, r.nonmanifold_edges);
  std::printf("  components   : %d\n  volume       : %.6f\n  closed       : %s\n", r.components,
              r.volume, r.closed ? "yes" : "NO");
  return (r.ok && r.closed && r.components == 1 && r.volume > 0.0f) ? 0 : 1;
}

int make_arc_stroke(Stroke* s, const Vec3& centre, const Vec3& normal, float span, int points) {
  Vec3 tangent = cross(normal, Vec3(0.0f, 1.0f, 0.0f));
  if (length(tangent) < 1e-4f) tangent = cross(normal, Vec3(1.0f, 0.0f, 0.0f));
  tangent = normalize(tangent);
  s->path.clear();
  const float offset = (s->kind == 0 ? -0.30f : 0.35f) * s->radius;
  for (int i = 0; i < points; ++i) {
    const float t = (static_cast<float>(i) / static_cast<float>(points - 1) - 0.5f) * span;
    s->path.push_back(centre + tangent * t + normal * offset);
  }
  return points;
}

int do_sculpt_demo(const std::string& path, int resolution) {
  SceneParams p;
  p.preset = 1;  // start from the sphere
  Stroke arm;
  arm.kind = 0;
  arm.radius = 0.16f;
  arm.blend = 0.06f;
  make_arc_stroke(&arm, Vec3(0.45f, 0.30f, 0.0f), normalize(Vec3(0.6f, 0.7f, 0.0f)), 0.55f, 9);
  p.strokes.push_back(arm);

  Stroke dent;
  dent.kind = 1;
  dent.radius = 0.14f;
  dent.blend = 0.05f;
  make_arc_stroke(&dent, Vec3(0.0f, 0.55f, 0.0f), normalize(Vec3(0.0f, 1.0f, 0.0f)), 0.45f, 7);
  p.strokes.push_back(dent);

  const auto scene = build_scene(p);
  const Mesh mesh = surface_nets(*scene, scene_bounds(p), resolution);
  const MeshStats stats = analyse(mesh);
  const bool ok = write_obj(path, mesh);
  std::printf("sculpt-demo -> %s\n", path.c_str());
  std::printf("  strokes      : %zu add, %zu carve  (%zu capsule segments)\n", p.add_count(),
              p.carve_count(), p.segment_count());
  std::printf("  triangles    : %zu\n  components   : %d\n  volume       : %.6f\n",
              mesh.triangle_count(), stats.components, stats.volume);
  std::printf("  closed       : %s\n", stats.closed ? "yes" : "NO");
  return (ok && stats.closed && stats.components == 1) ? 0 : 1;
}

// Simulates what the viewer does for one mouse drag: a sequence of surface hits along an arc
// on the sphere, fed through StrokeBuilder. Verifies the P1 invariant without a window.
int do_stroke_sim(const std::string& path, int resolution) {
  SceneParams params;
  params.preset = 1;  // sphere of radius 0.60
  const auto base = build_scene(params);
  const float radius = 0.60f;

  StrokeBuildOptions opts;
  opts.kind = 0;
  opts.radius = 0.12f;
  opts.blend = 0.05f;

  // 40 "mouse positions" along a 60-degree arc on the sphere: way more hits than we need.
  const int samples = 40;
  const float span = 1.05f;  // ~60 degrees of arc
  StrokeBuilder builder;
  for (int i = 0; i < samples; ++i) {
    const float t = static_cast<float>(i) / static_cast<float>(samples - 1);
    const float angle = -0.5f * span + t * span;
    const Vec3 normal(std::cos(angle), std::sin(angle), 0.0f);
    const Vec3 surface = normal * radius;
    if (i == 0) {
      builder.begin(surface, normal, opts);
    } else {
      builder.add(surface, normal);
    }
  }
  const Stroke stroke = builder.finish();
  std::printf("stroke-sim: one drag across %d mouse positions\n", samples);
  std::printf("  accepted path points : %zu\n", stroke.path.size());
  std::printf("  rejected (spacing)   : %zu\n", builder.rejected());
  std::printf("  spacing              : %.4f\n", builder.spacing());
  std::printf("  capsule segments     : %zu\n", stroke.path.size() > 1 ? stroke.path.size() - 1 : 1);

  params.strokes.push_back(stroke);
  std::printf("  strokes in scene     : %zu (one drag = one stroke)\n", params.strokes.size());

  const auto scene = build_scene(params);
  const Mesh mesh = surface_nets(*scene, scene_bounds(params), resolution);
  const MeshStats stats = analyse(mesh);
  const bool ok = write_obj(path, mesh);
  std::printf("  export %s: %s\n", path.c_str(), ok ? "ok" : "FAILED");
  std::printf("  triangles            : %zu\n  closed               : %s\n  volume  %.5f -> %.5f\n",
              mesh.triangle_count(), stats.closed ? "yes" : "NO",
              analyse(surface_nets(*base, scene_bounds(params), resolution)).volume, stats.volume);

  const bool pass = stroke.path.size() >= 8 && params.strokes.size() == 1 && ok && stats.closed &&
                    stats.components == 1;
  std::printf("  verdict              : %s\n", pass ? "PASS (one drag -> one watertight stroke)" : "FAIL");
  return pass ? 0 : 1;
}

// Renders the four steps of the sculpting tutorial: sphere -> +stroke 1 -> +stroke 2 -> +carve.
int do_stages(const std::string& prefix, int w, int h) {
  auto arc_stroke = [](const Vec3& axis_a, const Vec3& axis_b, float sphere_r, float t0, float t1,
                       int n, float brush_r, int kind, float blend) {
    Stroke s;
    s.kind = kind;
    s.radius = brush_r;
    s.blend = blend;
    for (int i = 0; i < n; ++i) {
      const float t = t0 + (t1 - t0) * static_cast<float>(i) / static_cast<float>(n - 1);
      const Vec3 nrm = normalize(axis_a * std::cos(t) + axis_b * std::sin(t));
      const float offset = (kind == 0 ? -0.30f : 0.35f) * brush_r;
      s.path.push_back(nrm * sphere_r + nrm * offset);
    }
    return s;
  };

  const float R = 0.60f;
  SceneParams s1;
  s1.preset = 1;  // sphere

  SceneParams s2 = s1;
  s2.strokes.push_back(arc_stroke(Vec3(0, 1, 0), Vec3(1, 0, 0), R, -0.15f, 1.15f, 9, 0.13f, 0, 0.05f));

  SceneParams s3 = s2;
  s3.strokes.push_back(arc_stroke(Vec3(0, 1, 0), Vec3(0, 0, 1), R, -0.10f, 0.95f, 9, 0.10f, 0, 0.05f));

  // a bigger, clearly visible dent carved on the front face
  SceneParams s4 = s3;
  s4.strokes.push_back(arc_stroke(Vec3(1, 0, 0), Vec3(0, 0, 1), R, -0.55f, 0.35f, 8, 0.19f, 1, 0.05f));

  const SceneParams* stages[4] = {&s1, &s2, &s3, &s4};
  const char* names[4] = {"step1_sphere", "step2_one_build_stroke", "step3_second_stroke",
                          "step4_carve_stroke"};
  RenderSettings rs;
  rs.width = w;
  rs.height = h;
  std::vector<unsigned char> rgb(static_cast<std::size_t>(3) * w * h);
  for (int i = 0; i < 4; ++i) {
    const auto scene = build_scene(*stages[i]);
    RenderStats stats;
    render_cpu_threaded(*scene, Camera{}, rs, rgb.data(), &stats, 6);
    const std::string file = prefix + names[i] + ".ppm";
    if (!write_ppm(file, w, h, rgb.data())) {
      std::fprintf(stderr, "cannot write %s\n", file.c_str());
      return 1;
    }
    const Mesh mesh = surface_nets(*scene, scene_bounds(*stages[i]), 64);
    const MeshStats ms = analyse(mesh);
    std::printf("%-26s strokes=%zu (add %zu / carve %zu, %zu segments)  tris=%zu  volume=%.4f  closed=%s\n",
                names[i], stages[i]->strokes.size(), stages[i]->add_count(),
                stages[i]->carve_count(), stages[i]->segment_count(), mesh.triangle_count(),
                ms.volume, ms.closed ? "yes" : "NO");
  }
  std::printf("wrote 4 stage images as %s*.ppm (%dx%d)\n", prefix.c_str(), w, h);
  return 0;
}

// Builds one stroke along an arc on the base model; `shape`/`style` choose the brush.
Stroke make_arc(float sphere_radius, float t0, float t1, int points, float brush_radius, int kind,
                int shape, int style) {
  Stroke s;
  s.kind = kind;
  s.shape = shape;
  s.style = style;
  s.radius = brush_radius;
  s.blend = 0.05f;
  for (int i = 0; i < points; ++i) {
    const float t = t0 + (t1 - t0) * static_cast<float>(i) / static_cast<float>(points - 1);
    const Vec3 n = normalize(Vec3(std::cos(t), std::sin(t), 0.25f));
    const float offset = (kind == 0 ? -0.30f : 0.35f) * brush_radius;
    s.path.push_back(n * (sphere_radius + offset));
    s.normals.push_back(n);
  }
  return s;
}

// One stroke per brush shape, rendered and exported, so the shapes can be compared side by side.
int do_brush_shapes(const std::string& prefix, int resolution) {
  const BrushShape shapes[5] = {BrushShape::kBall, BrushShape::kBox, BrushShape::kPlate,
                                BrushShape::kRod, BrushShape::kCone};
  RenderSettings rs;
  rs.width = 480;
  rs.height = 360;
  std::vector<unsigned char> rgb(static_cast<std::size_t>(3) * rs.width * rs.height);
  std::printf("%-8s %9s %9s %9s  %s\n", "shape", "tris", "volume", "closed", "stats");
  bool ok = true;
  for (int i = 0; i < 5; ++i) {
    SceneParams p;
    p.preset = 1;  // sphere
    p.strokes.push_back(make_arc(0.60f, -0.10f, 1.05f, 10, 0.21f, 0, static_cast<int>(shapes[i]), 0));
    const auto scene = build_scene(p);
    const Mesh mesh = surface_nets(*scene, scene_bounds(p), resolution);
    const MeshStats st = analyse(mesh);
    const std::string name = prefix + brush_shape_name(shapes[i]);
    ok = ok && write_obj(name + ".obj", mesh);
    RenderStats render_stats;
    render_cpu_threaded(*scene, orbit_camera(0.9f, 0.42f, 2.25f), rs, rgb.data(), &render_stats, 6);
    ok = ok && write_ppm(name + ".ppm", rs.width, rs.height, rgb.data());
    std::printf("%-8s %9zu %9.5f %9s  bnd=%d nm=%d comps=%d  %s\n", brush_shape_name(shapes[i]),
                mesh.triangle_count(), st.volume, st.closed ? "yes" : "NO", st.boundary_edges,
                st.nonmanifold_edges, st.components, (name + ".obj").c_str());
    ok = ok && st.closed && st.components == 1;
  }
  std::printf("brush-shapes: %s\n", ok ? "PASS" : "FAIL");
  return ok ? 0 : 1;
}

// Same stroke path, boolean vs clay: shows the difference in feel and in volume.
int do_clay_demo(const std::string& path, int resolution) {
  bool ok = true;
  float volumes[2] = {0, 0};
  for (int style = 0; style < 2; ++style) {
    SceneParams p;
    p.preset = 1;
    p.strokes.push_back(make_arc(0.60f, -0.10f, 1.05f, 10, 0.21f, 0, 0, style));
    const auto scene = build_scene(p);
    const Mesh mesh = surface_nets(*scene, scene_bounds(p), resolution);
    const MeshStats st = analyse(mesh);
    volumes[style] = st.volume;
    const std::string name = style == 0 ? (path + ".boolean.obj") : path;
    ok = ok && write_obj(name, mesh) && st.closed && st.components == 1;
    RenderSettings rs;
    rs.width = 480;
    rs.height = 360;
    std::vector<unsigned char> rgb(static_cast<std::size_t>(3) * rs.width * rs.height);
    RenderStats render_stats;
    render_cpu_threaded(*scene, orbit_camera(0.9f, 0.42f, 2.25f), rs, rgb.data(), &render_stats, 6);
    ok = ok && write_ppm((style == 0 ? path + ".boolean.ppm" : path + ".clay.ppm"), rs.width,
                         rs.height, rgb.data());
    std::printf("%-8s volume %.5f  tris %zu  closed %s  -> %s\n",
                style == 0 ? "boolean" : "clay", st.volume, mesh.triangle_count(),
                st.closed ? "yes" : "NO", name.c_str());
  }
  const bool pass = ok && volumes[1] > volumes[0];
  std::printf("clay-demo: %s (clay adds more volume than boolean)\n", pass ? "PASS" : "FAIL");
  return pass ? 0 : 1;
}

// A test plaque: five parallel straight strokes on the front face of a box, one per brush shape,
// so the cross-sections can be compared directly.
int do_shape_plaque(const std::string& ppm_path, const std::string& obj_path, int resolution) {
  SceneParams p;
  p.preset = 2;  // box preset: half extents (0.50, 0.35, 0.40)
  const float front = 0.40f;
  const int shapes = 5;
  float row_y[5] = {0.20f, 0.10f, 0.0f, -0.10f, -0.20f};
  for (int i = 0; i < shapes; ++i) {
    Stroke s;
    s.kind = 0;
    s.shape = i;
    s.style = 0;
    s.radius = 0.075f;
    s.blend = 0.02f;
    for (int k = 0; k <= 8; ++k) {
      const float t = -0.28f + 0.56f * static_cast<float>(k) / 8.0f;
      s.path.push_back(Vec3(t, row_y[i], front - 0.30f * s.radius));
      s.normals.push_back(Vec3(0.0f, 0.0f, 1.0f));
    }
    p.strokes.push_back(s);
  }

  const auto scene = build_scene(p);
  RenderSettings rs;
  rs.width = 760;
  rs.height = 460;
  std::vector<unsigned char> rgb(static_cast<std::size_t>(3) * rs.width * rs.height);
  Camera cam;
  cam.eye = Vec3(0.62f, 0.46f, 1.62f);
  cam.target = Vec3(0.0f, 0.0f, 0.0f);
  cam.up = Vec3(0.0f, 1.0f, 0.0f);
  RenderStats stats;
  render_cpu_threaded(*scene, cam, rs, rgb.data(), &stats, 6);
  bool ok = write_ppm(ppm_path, rs.width, rs.height, rgb.data());

  const Mesh mesh = surface_nets(*scene, scene_bounds(p), resolution);
  const MeshStats ms = analyse(mesh);
  ok = ok && write_obj(obj_path, mesh);
  std::printf("shape-plaque -> %s  (%dx%d), %s\n", ppm_path.c_str(), rs.width, rs.height,
              obj_path.c_str());
  std::printf("  strokes %zu  volumes/segments: %zu   tris %zu  bnd %d  nm %d  comps %d  closed %s\n",
              p.strokes.size(), p.segment_count(), mesh.triangle_count(), ms.boundary_edges,
              ms.nonmanifold_edges, ms.components, ms.closed ? "yes" : "NO");
  std::printf("  shape-plaque: %s\n", (ok && ms.closed) ? "PASS" : "FAIL");
  return (ok && ms.closed) ? 0 : 1;
}

// Same plaque but two strokes: boolean vs clay, to compare the feel.
int do_feel_plaque(const std::string& ppm_path, const std::string& obj_path, int resolution) {
  SceneParams p;
  p.preset = 2;
  const float front = 0.40f;
  for (int style = 0; style < 2; ++style) {
    Stroke s;
    s.kind = 0;
    s.shape = 0;
    s.style = style;
    s.radius = 0.085f;
    s.blend = 0.05f;
    const float y = (style == 0) ? 0.11f : -0.11f;
    for (int k = 0; k <= 8; ++k) {
      const float t = -0.28f + 0.56f * static_cast<float>(k) / 8.0f;
      s.path.push_back(Vec3(t, y, front - 0.30f * s.radius));
      s.normals.push_back(Vec3(0.0f, 0.0f, 1.0f));
    }
    p.strokes.push_back(s);
  }

  const auto scene = build_scene(p);
  RenderSettings rs;
  rs.width = 760;
  rs.height = 460;
  std::vector<unsigned char> rgb(static_cast<std::size_t>(3) * rs.width * rs.height);
  Camera cam;
  cam.eye = Vec3(0.62f, 0.46f, 1.62f);
  cam.target = Vec3(0.0f, 0.0f, 0.0f);
  cam.up = Vec3(0.0f, 1.0f, 0.0f);
  RenderStats stats;
  render_cpu_threaded(*scene, cam, rs, rgb.data(), &stats, 6);
  bool ok = write_ppm(ppm_path, rs.width, rs.height, rgb.data());

  const Mesh mesh = surface_nets(*scene, scene_bounds(p), resolution);
  const MeshStats ms = analyse(mesh);
  ok = ok && write_obj(obj_path, mesh);
  std::printf("feel-plaque -> %s  (%dx%d), %s\n", ppm_path.c_str(), rs.width, rs.height,
              obj_path.c_str());
  std::printf("  volume %0.5f  tris %zu  bnd %d  nm %d  comps %d  closed %s\n", ms.volume,
              mesh.triangle_count(), ms.boundary_edges, ms.nonmanifold_edges, ms.components,
              ms.closed ? "yes" : "NO");
  std::printf("  feel-plaque: %s\n", (ok && ms.closed) ? "PASS" : "FAIL");
  return (ok && ms.closed) ? 0 : 1;
}

// Renders the three painter-tool features: view-space decal, clay profiles, X symmetry.
int do_painter_demo(const std::string& prefix, int resolution) {
  RenderSettings rs;
  rs.width = 760;
  rs.height = 460;
  std::vector<unsigned char> rgb(static_cast<std::size_t>(3) * rs.width * rs.height);
  bool ok = true;

  auto render_to = [&](const SceneParams& p, const std::string& file, const Camera& cam) {
    const auto scene = build_scene(p);
    RenderStats st;
    render_cpu_threaded(*scene, cam, rs, rgb.data(), &st, 6);
    ok = ok && write_ppm(file, rs.width, rs.height, rgb.data());
    const Mesh mesh = surface_nets(*scene, scene_bounds(p), resolution);
    const MeshStats ms = analyse(mesh);
    ok = ok && ms.closed;
    std::printf("  %-34s tris %6zu  volume %.5f  closed %s\n", file.c_str(), mesh.triangle_count(),
                ms.volume, ms.closed ? "yes" : "NO");
  };

  // ---- 1. surface-space vs view-space brush: two spheres, same pill stroke
  {
    Camera cam;
    SceneParams p;
    p.preset = 0;
    p.mode = 3;
    p.sphere_radius = 0.42f;
    // two spheres side by side: left = surface-space stroke, right = view-space stroke
    auto left_sphere = std::make_shared<Translate>(std::make_shared<Sphere>(0.42f), Vec3(-0.80f, 0.0f, 0.0f));
    auto right_sphere = std::make_shared<Translate>(std::make_shared<Sphere>(0.42f), Vec3(0.80f, 0.0f, 0.0f));
    // the strokes are added through SceneParams, so build the base twice with a custom union
    const Vec3 forward = normalize(cam.target - cam.eye);
    const Vec3 right = normalize(cross(forward, cam.up));
    const Vec3 up = cross(right, forward);
    for (int space = 0; space < 2; ++space) {
      Stroke st;
      st.kind = 0;
      st.shape = static_cast<int>(BrushShape::kPill);
      st.style = 0;
      st.space = space;
      st.radius = 0.15f;
      st.blend = 0.03f;
      st.view_u = right;
      st.view_v = up;
      st.view_w = forward;
      const float cx = space == 0 ? -0.80f : 0.80f;
      const Vec3 centre(cx, 0.0f, 0.0f);
      for (int k = 0; k <= 8; ++k) {
        const float a = -0.60f + 1.20f * static_cast<float>(k) / 8.0f;
        const Vec3 n = normalize(Vec3(std::sin(a), 0.18f, std::cos(a)));
        st.path.push_back(centre + n * 0.42f);
        st.normals.push_back(n);
      }
      p.strokes.push_back(st);
    }
    (void)left_sphere;
    (void)right_sphere;
    SceneParams scene = p;
    scene.preset = 2;  // placeholder so the base is a quiet box; real spheres come from the union below
    // build: two spheres + strokes
    NodePtr base = std::make_shared<Union>(std::vector<NodePtr>{left_sphere, right_sphere});
    SceneParams sp;
    sp.preset = 1;  // only used for the AABB seed
    NodePtr node = base;
    for (const Stroke& st : p.strokes) {
      const NodePtr brush_node = build_stroke_node(st);
      if (!brush_node) continue;
      node = std::make_shared<SmoothUnion>(node, brush_node, 0.07f);
    }
    RenderStats rst;
    render_cpu_threaded(*node, cam, rs, rgb.data(), &rst, 6);
    ok = ok && write_ppm(prefix + "view_space.ppm", rs.width, rs.height, rgb.data());
    MeshStats ms;
    const Mesh mesh = surface_nets(*node, node->aabb().expanded(0.02f), resolution);
    ms = analyse(mesh);
    ok = ok && ms.closed;
    std::printf("  %-34s tris %6zu  volume %.5f  bnd %d  nm %d  comps %d  closed %s\n",
                (prefix + "view_space.ppm").c_str(), mesh.triangle_count(), ms.volume,
                ms.boundary_edges, ms.nonmanifold_edges, ms.components, ms.closed ? "yes" : "NO");
    // per-piece diagnostics: which of the two spheres/strokes is not watertight?
    for (int space = 0; space < 2; ++space) {
      NodePtr piece = space == 0 ? NodePtr(left_sphere) : NodePtr(right_sphere);
      const NodePtr brush_node = build_stroke_node(p.strokes[space]);
      if (brush_node) piece = std::make_shared<SmoothUnion>(piece, brush_node, 0.03f);
      const Mesh pm = surface_nets(*piece, piece->aabb().expanded(0.02f), resolution);
      const MeshStats pms = analyse(pm);
      if (!pms.closed) {
        std::printf("    piece %d (%s space) not watertight: bnd %d  nm %d  comps %d\n", space,
                    space == 0 ? "surface" : "view", pms.boundary_edges, pms.nonmanifold_edges,
                    pms.components);
      }
    }
  }

  // ---- 2. clay profiles on a plaque: boolean + linear + dome + plateau + spike
  {
    Camera cam;
    cam.eye = Vec3(0.62f, 0.46f, 1.62f);
    cam.target = Vec3(0.0f, 0.0f, 0.0f);
    cam.up = Vec3(0.0f, 1.0f, 0.0f);
    SceneParams p;
    p.preset = 2;
    const float rows[5] = {0.30f, 0.15f, 0.0f, -0.15f, -0.30f};
    for (int style = 0; style < 5; ++style) {
      Stroke s;
      s.kind = 0;
      s.shape = static_cast<int>(BrushShape::kBall);
      s.style = style;
      s.radius = 0.09f;
      s.blend = 0.04f;
      for (int k = 0; k <= 8; ++k) {
        const float t = -0.30f + 0.60f * static_cast<float>(k) / 8.0f;
        s.path.push_back(Vec3(t, rows[style], 0.40f - 0.30f * s.radius));
        s.normals.push_back(Vec3(0.0f, 0.0f, 1.0f));
      }
      p.strokes.push_back(s);
    }
    for (int style = 0; style < 5; ++style) {
      SceneParams one;
      one.preset = 2;
      one.strokes.push_back(p.strokes[style]);
      const MeshStats ms = analyse(surface_nets(*build_scene(one), scene_bounds(one), resolution));
      std::printf("  profile %-13s volume %.5f  closed %s\n", brush_style_name(static_cast<BrushStyle>(style)),
                  ms.volume, ms.closed ? "yes" : "NO");
      ok = ok && ms.closed;
    }
    render_to(p, prefix + "profiles.ppm", cam);
  }

  // ---- 3. X symmetry: one stroke on the right, mirrored to the left
  {
    Camera cam;
    SceneParams p;
    p.preset = 1;
    p.symmetry = 1;
    Stroke s;
    s.kind = 0;
    s.shape = static_cast<int>(BrushShape::kBall);
    s.style = 0;
    s.radius = 0.16f;
    s.blend = 0.04f;
    for (int k = 0; k <= 8; ++k) {
      const float t = -0.38f + 0.76f * static_cast<float>(k) / 8.0f;
      const Vec3 n = normalize(Vec3(0.66f, t, 0.75f));
      s.path.push_back(n * 0.60f);
      s.normals.push_back(n);
    }
    p.strokes.push_back(s);
    p.strokes.push_back(mirror_x(s));
    render_to(p, prefix + "symmetry.ppm", cam);
  }

  std::printf("painter-demo: %s\n", ok ? "PASS" : "FAIL");
  return ok ? 0 : 1;
}

// ---------------------------------------------------------------------------------------------
// story: the full loop (sculpt -> save -> export -> reload) rendered as a sequence of frames plus a
// caption list. The frames are turned into a video by scripts/make-story-video.py.
// ---------------------------------------------------------------------------------------------
namespace {

Stroke story_arc(int kind, int shape, int style, int space, float radius, float blend, float t0,
                 float t1, float height, float side) {
  Stroke s;
  s.kind = kind;
  s.shape = shape;
  s.style = style;
  s.space = space;
  s.radius = radius;
  s.blend = blend;
  s.view_u = Vec3(1, 0, 0);
  s.view_v = Vec3(0, 1, 0);
  s.view_w = Vec3(0, 0, 1);
  for (int i = 0; i < 10; ++i) {
    const float t = t0 + (t1 - t0) * static_cast<float>(i) / 9.0f;
    const Vec3 n = normalize(Vec3(std::cos(t) * side, height + std::sin(t) * 0.55f, 0.80f));
    const float offset = (kind == 0 ? -0.30f : 0.35f) * radius;
    s.path.push_back(n * 0.60f + n * offset);
    s.normals.push_back(n);
  }
  return s;
}

}  // namespace

int do_story(const std::string& out_dir, int resolution, int width, int height) {
  std::error_code ec;
  std::filesystem::create_directories(out_dir, ec);
  if (ec) {
    std::fprintf(stderr, "cannot create %s\n", out_dir.c_str());
    return 1;
  }

  char path[512];
  std::snprintf(path, sizeof(path), "%s/story_captions.txt", out_dir.c_str());
  std::FILE* captions = std::fopen(path, "w");
  if (!captions) {
    std::fprintf(stderr, "cannot write %s\n", path);
    return 1;
  }

  RenderSettings rs;
  rs.width = width;
  rs.height = height;
  std::vector<unsigned char> rgb(static_cast<std::size_t>(3) * width * height);
  int frame = 0;

  auto emit = [&](const SceneParams& p, const std::string& caption) {
    const auto scene = build_scene(p);
    char cam_yaw = 0;
    (void)cam_yaw;
    const Camera cam = orbit_camera(0.95f + 0.012f * static_cast<float>(frame), 0.40f,
                                    2.35f + 0.10f * std::sin(0.35f * static_cast<float>(frame)));
    RenderStats stats;
    render_cpu_threaded(*scene, cam, rs, rgb.data(), &stats, 6);
    char fn[512];
    std::snprintf(fn, sizeof(fn), "%s/frame_%03d.ppm", out_dir.c_str(), frame);
    write_ppm(fn, width, height, rgb.data());
    std::fprintf(captions, "%03d|%s\n", frame, caption.c_str());
    std::printf("[%02d] %s\n", frame, caption.c_str());
    if (getenv("PRINTSDF_STORY_DIAG")) {
      const Mesh probe = surface_nets(*scene, scene_bounds(p), 96);
      const MeshStats pst = analyse(probe);
      std::printf("     diag: bnd %d  nm %d  comps %d  closed %s  volume %.5f\n",
                  pst.boundary_edges, pst.nonmanifold_edges, pst.components,
                  pst.closed ? "yes" : "NO", pst.volume);
    }
    ++frame;
  };

  SceneParams p;
  p.preset = 1;  // sphere base

  emit(p, "1  start: press 1 for the sphere base");

  p.strokes.push_back(story_arc(0, static_cast<int>(BrushShape::kBall), 0, 0, 0.105f, 0.04f, -0.55f, 0.05f, 0.42f, 1.0f));
  emit(p, "2  Tab -> sculpt, drag once: one continuous stroke (build)");

  p.strokes.push_back(story_arc(0, static_cast<int>(BrushShape::kBall), 0, 0, 0.105f, 0.04f, -0.55f, 0.05f, 0.42f, -1.0f));
  emit(p, "3  second drag on the other side: strokes 2");

  p.strokes.push_back(story_arc(1, static_cast<int>(BrushShape::kBall), 0, 0, 0.105f, 0.03f, 0.55f, 1.25f, -0.05f, 1.0f));
  emit(p, "4  hold Ctrl and drag: carve a groove (strokes 3)");

  p.strokes.push_back(story_arc(0, static_cast<int>(BrushShape::kPlate), 0, 0, 0.10f, 0.03f, -1.15f, -0.45f, 0.02f, 1.0f));
  emit(p, "5  press 3 -> shape plate: a flat chisel band");

  p.strokes.push_back(story_arc(0, static_cast<int>(BrushShape::kPill), 0, 1, 0.105f, 0.04f, 0.45f, 1.15f, 0.28f, -1.0f));
  emit(p, "6  press V -> view space, pill: a screen-space decal");

  p.strokes.push_back(story_arc(0, static_cast<int>(BrushShape::kBall), static_cast<int>(BrushStyle::kClayDome), 0, 0.105f, 0.05f, -1.25f, -0.65f, 0.26f, -1.0f));
  emit(p, "7  press 4 -> clay-dome: a rounded clay pile");

  p.strokes.push_back(story_arc(0, static_cast<int>(BrushShape::kBall), static_cast<int>(BrushStyle::kClayPlateau), 0, 0.105f, 0.05f, 0.10f, 0.75f, -0.30f, 1.0f));
  emit(p, "8  press 4 again -> clay-plateau: a flat-topped pile");

  p.symmetry = 1;
  p.strokes.push_back(story_arc(0, static_cast<int>(BrushShape::kBall), 0, 0, 0.10f, 0.04f, -0.35f, 0.25f, 0.12f, -1.0f));
  p.strokes.push_back(mirror_x(p.strokes.back()));
  emit(p, "9  press M -> X symmetry: one drag, both sides");

  char save_path[512];
  std::snprintf(save_path, sizeof(save_path), "%s/scene.json", out_dir.c_str());
  const bool saved = save_scene(save_path, p);
  std::error_code size_ec;
  const auto bytes = std::filesystem::file_size(save_path, size_ec);
  {
    char cap[512];
    std::snprintf(cap, sizeof(cap),
                  "10 press S -> scene.json saved (%zu strokes, %llu bytes, JSON v5)", p.strokes.size(),
                  static_cast<unsigned long long>(size_ec ? 0 : bytes));
    emit(p, cap);
  }

  char obj_path[512];
  char stl_path[512];
  std::snprintf(obj_path, sizeof(obj_path), "%s/out.obj", out_dir.c_str());
  std::snprintf(stl_path, sizeof(stl_path), "%s/out.stl", out_dir.c_str());
  const auto scene = build_scene(p);
  const Mesh mesh = surface_nets(*scene, scene_bounds(p), resolution);
  const MeshStats stats = analyse(mesh);
  const bool exported = write_obj(obj_path, mesh) && write_stl(stl_path, mesh);
  {
    char cap[512];
    std::snprintf(cap, sizeof(cap),
                  "11 press E -> out.obj + out.stl: %zu triangles, closed=%s, volume %.3f",
                  mesh.triangle_count(), stats.closed ? "yes" : "NO", stats.volume);
    emit(p, cap);
  }

  SceneParams reloaded;
  const bool loaded = load_scene(save_path, &reloaded);
  {
    char cap[512];
    std::snprintf(cap, sizeof(cap),
                  "12 press O -> reloaded scene.json: %zu strokes, symmetry %s, same shape",
                  reloaded.strokes.size(), reloaded.symmetry ? "on" : "off");
    emit(loaded ? reloaded : p, cap);
  }

  std::fclose(captions);
  std::printf("story: %d frames in %s\n", frame, out_dir.c_str());
  std::printf("  save   %s : %s\n", save_path, saved ? "ok" : "FAILED");
  std::printf("  export %s : %s   (%zu triangles, closed %s, volume %.5f)\n", obj_path,
              exported ? "ok" : "FAILED", mesh.triangle_count(), stats.closed ? "yes" : "NO",
              stats.volume);
  std::printf("  reload %s : %s (%zu strokes)\n", save_path, loaded ? "ok" : "FAILED",
              reloaded.strokes.size());
  const bool pass = saved && exported && loaded && stats.closed && reloaded.strokes.size() == p.strokes.size();
  std::printf("story: %s\n", pass ? "PASS (sculpt -> save -> export -> reload)" : "FAIL");
  return pass ? 0 : 1;
}

// Re-reads an exported file from disk and validates it independently of the mesh in memory.
int do_validate(const std::string& path) {
  std::error_code size_ec;
  const auto file_size = std::filesystem::file_size(path, size_ec);
  if (size_ec) {
    std::printf("validate: cannot open %s\n", path.c_str());
    return 1;
  }
  const bool stl = looks_like_stl(path);
  Mesh mesh;
  const bool parsed = stl ? read_stl_binary(path, &mesh) : read_obj(path, &mesh);
  std::printf("validate: %s (%s, %llu bytes)\n", path.c_str(), stl ? "binary STL" : "OBJ",
              static_cast<unsigned long long>(file_size));
  if (!parsed) {
    std::printf("  PARSE FAILED - the file is truncated or not a %s we can read\n",
                stl ? "binary STL" : "OBJ");
    std::printf("  verdict: FAIL\n");
    return 1;
  }

  const MeshStats stats = analyse(mesh);
  const printsdf::ExportReport rep = inspect_mesh(mesh);
  Aabb box;
  for (const Vec3& p : mesh.positions) box.expand(p);
  const Vec3 dim = box.size();

  std::printf("  vertices %zu   triangles %zu   min edge %.7f   max edge %.7f\n", rep.vertices,
              rep.triangles, rep.min_edge, rep.max_edge);
  std::printf("  bbox  %.3f x %.3f x %.3f   (diagonal %.3f, model units)\n", dim.x, dim.y, dim.z,
              rep.bbox_diagonal);
  std::printf("  boundary edges %zu   non-manifold edges %zu   degenerate triangles %zu\n",
              stats.boundary_edges, stats.nonmanifold_edges, rep.degenerate);
  std::printf("  components %d   euler V-E+F %d   signed volume %.6f\n", stats.components,
              rep.euler_characteristic, stats.volume);
  std::printf("  watertight %s   outward winding %s\n", stats.closed ? "YES" : "NO",
              rep.winding_consistent ? "YES" : "NO");

  // Printing hint: slicers read 1 model unit as 1 mm.
  const float target_mm = 40.0f;
  if (rep.bbox_diagonal > 1e-6f) {
    std::printf("  scale hint: at 1 unit = 1 mm this is %.1f mm across; scale x%.2f for %.0f mm\n",
                rep.bbox_diagonal, target_mm / rep.bbox_diagonal, target_mm);
  }

  const bool pass = rep.ok && stats.components == 1 && stats.volume > 0.0f;
  std::printf("  checks: %s\n", pass
                                  ? "watertight, manifold, consistent winding, genus 0, single body"
                                  : "see the values above (a FAIL means do not print it)");
  std::printf("  verdict: %s\n", pass ? "PASS - the file re-imports as one printable solid"
                                       : "FAIL");
  return pass ? 0 : 1;
}

int do_selftest() {
  int failures = 0;
  auto expect = [&](bool cond, const char* what) {
    std::printf("  [%s] %s\n", cond ? "ok" : "FAIL", what);
    if (!cond) ++failures;
  };

  std::printf("selftest: scene save/load\n");
  SceneParams a;
  a.preset = 4;
  a.sphere_radius = 0.61f;
  a.blend_k = 0.23f;
  const std::string path = "selftest_scene.json";
  expect(save_scene(path, a), "save_scene writes a file");
  SceneParams b;
  expect(load_scene(path, &b), "load_scene parses it back");
  expect(b.preset == a.preset, "preset index round trips");
  expect(std::fabs(b.sphere_radius - a.sphere_radius) < 1e-4f, "parameters round trip");

  std::printf("selftest: render\n");
  const auto scene = build_scene(b);
  RenderSettings rs;
  rs.width = 160;
  rs.height = 120;
  std::vector<unsigned char> rgb(static_cast<std::size_t>(3) * rs.width * rs.height, 0);
  RenderStats stats;
  render_cpu_threaded(*scene, Camera{}, rs, rgb.data(), &stats, 4);
  int non_dark = 0;
  for (std::size_t i = 0; i < rgb.size(); i += 3) non_dark += rgb[i] > 20 ? 1 : 0;
  expect(non_dark > 0, "image is not empty");

  std::printf("selftest: six showcase models (saved to selftest_presetN.obj)\n");
  std::printf("  %-10s %8s %9s %12s %6s %10s %7s\n", "preset", "tris", "boundary", "nonmanifold",
              "comps", "volume", "closed");
  for (int i = 0; i < static_cast<int>(Preset::kCount); ++i) {
    const ExportReport r = export_scene("selftest_preset" + std::to_string(i + 1) + ".obj", 128,
                                        params_for(i + 1));
    std::printf("  %-10s %8zu %9d %12d %6d %10.5f %7s\n", preset_name(static_cast<Preset>(i)),
                r.triangles, r.boundary_edges, r.nonmanifold_edges, r.components, r.volume,
                r.closed ? "yes" : "NO");
    // A hollow shell legitimately has two boundary surfaces (outer + inner); every other
    // preset is a single solid and must be one component.
    const bool hollow = (i == static_cast<int>(Preset::kThinShell));
    expect(r.ok, "obj written");
    expect(r.triangles > 100, "has triangles");
    expect(r.closed, "watertight");
    expect(r.nonmanifold_edges == 0, "no non-manifold edges");
    expect(hollow ? (r.components == 1 || r.components == 2) : (r.components == 1),
           hollow ? "1-2 components (hollow shell)" : "single component");
    expect(r.volume > 0.0f, "outward orientation");
  }

  std::printf("selftest: stroke sculpting (P1)\n");
  {
    // capsule primitive: distance to a thick segment
    const Capsule capsule(Vec3(0, 0, 0), Vec3(1, 0, 0), 0.1f);
    std::printf("  capsule: d(0.5,0.5,0)=%.4f  K=%.2f\n", capsule.eval(Vec3(0.5f, 0.5f, 0.0f)),
                capsule.lipschitz());
    expect(std::fabs(capsule.eval(Vec3(0.5f, 0.5f, 0.0f)) - 0.4f) < 1e-4f, "capsule distance");
    expect(std::fabs(capsule.eval(Vec3(0.5f, 0.0f, 0.0f)) + 0.1f) < 1e-4f, "capsule inside");

    SceneParams base;
    base.preset = 1;
    const float base_volume = analyse(surface_nets(*build_scene(base), scene_bounds(base), 96)).volume;

    // one continuous stroke of nine points: a single object, eight capsule segments
    SceneParams doc = base;
    Stroke line;
    line.kind = 0;
    line.radius = 0.12f;
    line.blend = 0.05f;
    for (int i = 0; i < 9; ++i) {
      line.path.push_back(Vec3(0.30f + 0.05f * i, 0.42f, 0.0f));
    }
    doc.strokes.push_back(line);
    expect(doc.strokes.size() == 1, "one drag = one stroke");
    expect(doc.segment_count() == 8, "nine points = eight capsule segments");

    const MeshStats ms = analyse(surface_nets(*build_scene(doc), scene_bounds(doc), 96));
    expect(ms.closed, "continuous stroke stays watertight");
    expect(ms.components == 1, "continuous stroke stays one component");
    expect(ms.volume > base_volume + 0.005f, "continuous stroke adds volume");

    // the same path stored as nine separate stamps must need more objects and more segments
    SceneParams stamps = base;
    for (int i = 0; i < 9; ++i) {
      Stroke s;
      s.kind = 0;
      s.radius = line.radius;
      s.blend = line.blend;
      s.path.push_back(line.path[i]);
      stamps.strokes.push_back(s);
    }
    expect(stamps.strokes.size() == 9, "nine stamps = nine objects");
    expect(stamps.segment_count() == 9, "nine stamps = nine segments");

    // carve stroke removes volume
    SceneParams carved = base;
    Stroke cut = line;
    cut.kind = 1;
    carved.strokes.push_back(cut);
    const MeshStats cs = analyse(surface_nets(*build_scene(carved), scene_bounds(carved), 96));
    expect(cs.closed, "carve stroke stays watertight");
    expect(cs.volume < base_volume - 0.005f, "carve stroke removes volume");

    // StrokeBuilder: spacing rejects dense input, and one drag still yields one stroke
    {
      StrokeBuildOptions opts;
      opts.radius = 0.12f;
      StrokeBuilder b;
      const Vec3 n(0, 0, 1);
      b.begin(Vec3(0, 0, 0.60f), n, opts);
      const int dense = 20;
      int accepted = 0;
      for (int i = 1; i <= dense; ++i) {
        // 10x denser than the spacing threshold
        const float step = 0.02f * static_cast<float>(i);
        if (b.add(Vec3(step, 0, 0.60f), n)) ++accepted;
      }
      expect(accepted < dense / 2, "dense mouse moves are thinned by spacing");
      const Stroke s = b.finish();
      expect(s.path.size() >= 2, "builder produced a path");
      expect(b.rejected() > 0, "builder counted rejected samples");
    }

    // JSON round trip keeps the whole path, and still accepts the old single-point format
    SceneParams reloaded;
    expect(scene_from_json(scene_to_json(doc), &reloaded), "scene with a path stroke parses");
    expect(reloaded.strokes.size() == 1 && reloaded.strokes[0].path.size() == 9,
           "all nine path points round trip");
    expect(std::fabs(reloaded.strokes[0].path[4].y - 0.42f) < 1e-4f, "path coordinate round trips");
    const std::string legacy = "{\"version\":2,\"mode\":1,\"strokes\":[{\"kind\":0,\"center\":[0.1,0.2,0.3],\"radius\":0.1,\"blend\":0.05}]}";
    SceneParams old;
    expect(scene_from_json(legacy, &old) && old.strokes.size() == 1 && old.strokes[0].path.size() == 1,
           "legacy single-point strokes still load");
  }

  std::printf("selftest: brush shapes + clay (A+C)\n");
  {
    // cylinder
    const Cylinder cyl(0.30f, 0.20f);
    expect(std::fabs(cyl.eval(Vec3(0.50f, 0.0f, 0.0f)) - 0.20f) < 1e-4f, "cylinder radial distance");
    expect(std::fabs(cyl.eval(Vec3(0.0f, 0.0f, 0.0f)) + 0.20f) < 1e-4f, "cylinder inside");
    expect(std::fabs(cyl.eval(Vec3(0.0f, 0.40f, 0.0f)) - 0.20f) < 1e-4f, "cylinder cap distance");

    // round cone with equal radii behaves like a capsule
    const RoundCone rc(Vec3(0, 0, 0), Vec3(1, 0, 0), 0.10f, 0.10f);
    expect(std::fabs(rc.eval(Vec3(0.5f, 0.5f, 0.0f)) - 0.40f) < 1e-3f, "round cone = capsule");

    // frame: rotating a box must not change distances, only where they are measured
    const Vec3 ex(0.7071068f, 0.7071068f, 0.0f);
    const Vec3 ey(-0.7071068f, 0.7071068f, 0.0f);
    auto box = std::make_shared<Box>(Vec3(0.25f, 0.25f, 0.25f));
    const Frame frame(box, Vec3(0.0f, 0.0f, 0.0f), ex, ey, Vec3(0.0f, 0.0f, 1.0f));
    expect(std::fabs(frame.eval(ex * 0.25f + ey * 0.25f)) < 1e-4f, "frame is isometric");
    expect(std::fabs(frame.eval(ex * 0.80f) - 0.55f) < 1e-3f, "frame external distance");

    // inflate pushes the surface out where the brush is
    auto sphere = std::make_shared<Sphere>(0.50f);
    auto brush = std::make_shared<Capsule>(Vec3(-0.2f, 0.55f, 0.0f), Vec3(0.2f, 0.55f, 0.0f), 0.12f);
    const Inflate clay(sphere, brush, 0.10f, 0.20f);
    expect(sphere->eval(Vec3(0.0f, 0.53f, 0.0f)) > 0.0f, "base sphere is outside at y=0.53");
    expect(clay.eval(Vec3(0.0f, 0.53f, 0.0f)) < sphere->eval(Vec3(0.0f, 0.53f, 0.0f)),
           "clay pulls that point toward the inside (surface moved out)");
    expect(clay.lipschitz() > 1.0f, "clay raises the Lipschitz bound");
    expect(std::fabs(clay.eval(Vec3(0.0f, -0.50f, 0.0f)) - sphere->eval(Vec3(0.0f, -0.50f, 0.0f))) < 1e-3f,
           "clay leaves the far side untouched");

    // the five shapes must be geometrically distinguishable on the same path
    float volumes[5] = {0, 0, 0, 0, 0};
    bool all_closed = true;
    for (int i = 0; i < 5; ++i) {
      SceneParams p;
      p.preset = 1;
      p.strokes.push_back(make_arc(0.60f, -0.10f, 1.05f, 10, 0.21f, 0, i, 0));
      const auto scene = build_scene(p);
      const Mesh mesh = surface_nets(*scene, scene_bounds(p), 96);
      const MeshStats st = analyse(mesh);
      volumes[i] = st.volume;
      all_closed = all_closed && st.closed && st.components == 1;
    }
    expect(all_closed, "all five brush shapes stay watertight");
    expect(std::fabs(volumes[0] - volumes[1]) > 1e-4f, "ball and box strokes differ");
    expect(std::fabs(volumes[0] - volumes[2]) > 1e-4f, "ball and plate strokes differ");
    expect(std::fabs(volumes[0] - volumes[3]) > 1e-4f, "ball and rod strokes differ");
    expect(std::fabs(volumes[0] - volumes[4]) > 1e-4f, "ball and cone strokes differ");

    // clay stroke: same path, different style -> watertight and more volume
    SceneParams sb;
    sb.preset = 1;
    sb.strokes.push_back(make_arc(0.60f, -0.10f, 1.05f, 10, 0.21f, 0, 0, 0));
    SceneParams sc;
    sc.preset = 1;
    sc.strokes.push_back(make_arc(0.60f, -0.10f, 1.05f, 10, 0.21f, 0, 0, 1));
    const MeshStats mb = analyse(surface_nets(*build_scene(sb), scene_bounds(sb), 80));
    const MeshStats mc = analyse(surface_nets(*build_scene(sc), scene_bounds(sc), 80));
    expect(mc.closed && mc.components == 1, "clay stroke stays watertight");
    expect(mc.volume > mb.volume, "clay adds more volume than the boolean stroke");
    expect(sc.clay_count() == 1 && sb.clay_count() == 0, "clay counter");

    // JSON v4 keeps shape/style/normals; v3 files (no shape) still load
    SceneParams doc = sc;
    doc.strokes[0].normals.clear();
    SceneParams reloaded;
    expect(scene_from_json(scene_to_json(doc), &reloaded), "scene with shape/style parses");
    expect(reloaded.strokes[0].shape == doc.strokes[0].shape, "shape round trips");
    expect(reloaded.strokes[0].style == doc.strokes[0].style, "style round trips");
    const std::string v3 = "{\"version\":3,\"mode\":1,\"strokes\":[{\"kind\":0,\"radius\":0.1,\"blend\":0.05,\"path\":[[0,0,0],[0.1,0,0]]}]}";
    SceneParams old;
    expect(scene_from_json(v3, &old) && old.strokes.size() == 1 && old.strokes[0].shape == 0,
           "v3 strokes load with default shape/style");
  }

  std::printf("selftest: view-space brush, clay profiles, X symmetry\n");
  {
    // slab: exact distance to an infinite slab
    const Slab slab(Vec3(0, 0, 1), -0.2f, 0.2f);
    expect(std::fabs(slab.eval(Vec3(0, 0, 0.5f)) - 0.3f) < 1e-5f, "slab outside distance");
    expect(std::fabs(slab.eval(Vec3(0, 0, 0.1f)) + 0.1f) < 1e-5f, "slab inside distance");
    expect(slab.eval(Vec3(5.0f, 5.0f, 0.0f)) < 0.0f, "slab is infinite in-plane");

    // inflate profiles differ in shape but not in sign
    auto sphere = std::make_shared<Sphere>(0.50f);
    auto brush = std::make_shared<Capsule>(Vec3(-0.2f, 0.5f, 0.0f), Vec3(0.2f, 0.5f, 0.0f), 0.12f);
    float profile_heights[4] = {0, 0, 0, 0};
    for (int profile = 0; profile < 4; ++profile) {
      const Inflate clay(sphere, brush, 0.10f, 0.20f, profile);
      float t = 0.0f;
      while (t < 0.2f && clay.eval(Vec3(0.0f, 0.50f + t, 0.0f)) < 0.0f) t += 1e-3f;
      profile_heights[profile] = t;
      expect(clay.lipschitz() > 1.0f, "profile raises the Lipschitz bound");
    }
    expect(profile_heights[1] > profile_heights[0], "dome pile is taller than the clay pile");
    expect(profile_heights[2] > profile_heights[0], "plateau pile is taller than the clay pile");
    // spike: same order of height, but much narrower -- check the volume it adds instead
    expect(profile_heights[2] > profile_heights[1], "plateau is the tallest profile");

    // view-space pill decal: watertight, and different from the surface-space sweep
    auto make_stroke = [](int space) {
      Stroke s;
      s.kind = 0;
      s.shape = static_cast<int>(BrushShape::kPill);
      s.style = 0;
      s.space = space;
      s.radius = 0.12f;
      s.blend = 0.04f;
      s.view_w = Vec3(0, 0, 1);
      s.view_u = Vec3(1, 0, 0);
      s.view_v = Vec3(0, 1, 0);
      for (int k = 0; k <= 8; ++k) {
        const float t = -0.30f + 0.60f * static_cast<float>(k) / 8.0f;
        s.path.push_back(Vec3(t, 0.30f, 0.40f));
        s.normals.push_back(Vec3(0, 0, 1));
      }
      return s;
    };
    SceneParams pv;
    pv.preset = 2;
    pv.strokes.push_back(make_stroke(1));
    const Mesh vmesh = surface_nets(*build_scene(pv), scene_bounds(pv), 96);
    const MeshStats vms = analyse(vmesh);
    expect(vms.closed, "view-space pill stays watertight");
    expect(vms.components == 1, "view-space pill is one component");

    SceneParams ps;
    ps.preset = 2;
    ps.strokes.push_back(make_stroke(0));
    const MeshStats sms = analyse(surface_nets(*build_scene(ps), scene_bounds(ps), 96));
    expect(std::fabs(vms.volume - sms.volume) > 1e-4f, "view-space and surface-space sweeps differ");

    // five styles are distinguishable, all watertight
    float volumes[5] = {0, 0, 0, 0, 0};
    bool all_closed = true;
    for (int style = 0; style < 5; ++style) {
      SceneParams p;
      p.preset = 2;
      Stroke s;
      s.kind = 0;
      s.shape = static_cast<int>(BrushShape::kBall);
      s.style = style;
      s.radius = 0.12f;
      s.blend = 0.05f;
      for (int k = 0; k <= 8; ++k) {
        const float t = -0.28f + 0.56f * static_cast<float>(k) / 8.0f;
        s.path.push_back(Vec3(t, 0.0f, 0.40f - 0.30f * s.radius));
        s.normals.push_back(Vec3(0, 0, 1));
      }
      p.strokes.push_back(s);
      const MeshStats ms = analyse(surface_nets(*build_scene(p), scene_bounds(p), 96));
      volumes[style] = ms.volume;
      if (getenv("PRINTSDF_STORY_DIAG")) {
        std::printf("    style %d: bnd %d nm %d comps %d closed %s volume %.5f\n", style,
                    ms.boundary_edges, ms.nonmanifold_edges, ms.components,
                    ms.closed ? "yes" : "NO", ms.volume);
      }
      all_closed = all_closed && ms.closed;
    }
    expect(all_closed, "all five clay styles stay watertight");
    expect(std::fabs(volumes[1] - volumes[0]) > 1e-4f, "clay differs from boolean");
    expect(std::fabs(volumes[2] - volumes[1]) > 1e-4f, "dome differs from linear");
    expect(std::fabs(volumes[3] - volumes[2]) > 1e-4f, "plateau differs from dome");
    expect(std::fabs(volumes[4] - volumes[3]) > 1e-4f, "spike differs from plateau");

    // mirror_x: symmetric bounds, same volume, JSON round trip
    SceneParams sym;
    sym.preset = 1;
    sym.symmetry = 1;
    Stroke s;
    s.kind = 0;
    s.shape = static_cast<int>(BrushShape::kBall);
    s.radius = 0.12f;
    for (int k = 0; k <= 6; ++k) {
      s.path.push_back(Vec3(0.45f, -0.20f + 0.07f * k, 0.35f));
      s.normals.push_back(normalize(Vec3(0.6f, 0.0f, 0.8f)));
    }
    sym.strokes.push_back(s);
    const Stroke mirrored = mirror_x(s);
    sym.strokes.push_back(mirrored);
    expect(std::fabs(mirrored.path.front().x + s.path.front().x) < 1e-6f, "mirror flips x");
    expect(std::fabs(mirrored.path.front().y - s.path.front().y) < 1e-6f, "mirror keeps y");
    const SceneParams reloaded2 = [&] {
      SceneParams out;
      scene_from_json(scene_to_json(sym), &out);
      return out;
    }();
    expect(reloaded2.symmetry == 1, "symmetry flag round trips");
    expect(reloaded2.strokes.size() == 2, "mirrored strokes round trip");
    const Mesh smesh = surface_nets(*build_scene(sym), scene_bounds(sym), 96);
    const MeshStats syms = analyse(smesh);
    expect(syms.closed, "mirrored pair stays watertight");
    Aabb b;
    for (const Vec3& q : smesh.positions) b.expand(q);
    expect(std::fabs(b.lo.x + b.hi.x) < 0.02f, "mirrored pair is symmetric in x");
  }

  std::printf("selftest: export -> re-read -> validate\n");
  {
    SceneParams p;
    p.preset = 2;  // box
    Stroke s;
    s.kind = 0;
    s.shape = static_cast<int>(BrushShape::kBall);
    s.radius = 0.12f;
    s.blend = 0.05f;
    for (int k = 0; k <= 8; ++k) {
      const float t = -0.28f + 0.56f * static_cast<float>(k) / 8.0f;
      s.path.push_back(Vec3(t, 0.0f, 0.40f - 0.30f * s.radius));
      s.normals.push_back(Vec3(0, 0, 1));
    }
    p.strokes.push_back(s);

    const auto scene = build_scene(p);
    const Mesh mesh = surface_nets(*scene, scene_bounds(p), 96);
    const MeshStats written = analyse(mesh);

    const bool obj_ok = write_obj("selftest_export.obj", mesh);
    const bool stl_ok = write_stl("selftest_export.stl", mesh);
    expect(obj_ok && stl_ok, "export wrote OBJ and STL");

    Mesh from_obj;
    Mesh from_stl;
    expect(read_obj("selftest_export.obj", &from_obj), "OBJ re-parses");
    expect(read_stl_binary("selftest_export.stl", &from_stl), "binary STL re-parses");
    expect(from_obj.triangles.size() == mesh.triangles.size(), "OBJ keeps every triangle");
    expect(from_stl.triangles.size() == mesh.triangles.size(), "STL keeps every triangle");

    const MeshStats obj_stats = analyse(from_obj);
    const MeshStats stl_stats = analyse(from_stl);
    const printsdf::ExportReport obj_rep = inspect_mesh(from_obj);
    const printsdf::ExportReport stl_rep = inspect_mesh(from_stl);
    std::printf("  OBJ: %zu tris, closed %s, volume %.5f, euler %d\n", obj_rep.triangles,
                obj_stats.closed ? "yes" : "NO", obj_stats.volume, obj_rep.euler_characteristic);
    std::printf("  STL: %zu tris, closed %s, volume %.5f, euler %d\n", stl_rep.triangles,
                stl_stats.closed ? "yes" : "NO", stl_stats.volume, stl_rep.euler_characteristic);
    expect(obj_rep.ok, "re-imported OBJ is printable (watertight, manifold, genus 0)");
    expect(stl_rep.ok, "re-imported STL is printable");
    expect(std::fabs(obj_stats.volume - written.volume) < 1e-3f, "OBJ volume matches the source");
    expect(std::fabs(stl_stats.volume - written.volume) < 1e-3f, "STL volume matches the source");
  }

  std::printf("selftest: %s (%d failures)\n", failures == 0 ? "PASS" : "FAIL", failures);
  return failures == 0 ? 0 : 1;
}

}  // namespace

int main(int argc, char** argv) {
  const std::vector<std::string> args(argv + 1, argv + argc);
  if (args.empty()) { usage(); return 0; }

  if (args[0] == "presets") return do_presets();

  if (args[0] == "demo") {
    const int w = args.size() > 2 ? std::atoi(args[1].c_str()) : 800;
    const int h = args.size() > 2 ? std::atoi(args[2].c_str()) : 600;
    const int preset = args.size() > 3 ? std::atoi(args[3].c_str()) : 0;
    return do_render(w, h, preset);
  }

  if (args[0] == "eval") {
    if (args.size() < 4) { usage(); return 1; }
    const Vec3 p(std::atof(args[1].c_str()), std::atof(args[2].c_str()), std::atof(args[3].c_str()));
    const int preset = args.size() > 4 ? std::atoi(args[4].c_str()) : 0;
    const auto scene = build_scene(params_for(preset));
    const float f = scene->eval(p);
    const Vec3 g = scene->grad(p);
    const float k = scene->lipschitz();
    std::printf("f(p)        = %+.6f  (%s)\n", f, f < 0.0f ? "inside" : "outside");
    std::printf("grad        = (%+.4f, %+.4f, %+.4f)  |grad| = %.4f\n", g.x, g.y, g.z, length(g));
    std::printf("lipschitz K = %.4f\nsafe step   = %.6f\n", k, f / k);
    return 0;
  }

  if (args[0] == "attrs") {
    if (args.size() < 4) { usage(); return 1; }
    const Vec3 p(std::atof(args[1].c_str()), std::atof(args[2].c_str()), std::atof(args[3].c_str()));
    const std::string scene_arg = args.size() > 4 ? args[4] : "0";
    SceneParams params;
    if (!scene_from_arg(scene_arg, 0, &params)) {
      std::printf("attrs: cannot load %s\n", scene_arg.c_str());
      return 1;
    }
    const auto scene = build_scene(params);
    const SdfSample s = scene->sample(p);
    const Vec3 g = scene->grad(p);
    const float k = scene->lipschitz();
    std::printf("f(p)        = %+.6f  (%s)\n", s.distance,
                s.distance < 0.0f ? "inside" : "outside");
    std::printf("material    = %d%s\n", s.material, s.material < 0 ? "  (untagged or tied)" : "");
    std::printf("source      = %d%s\n", s.source, s.source < 0 ? "  (untagged or tied)" : "");
    std::printf("grad        = (%+.4f, %+.4f, %+.4f)  |grad| = %.4f\n", g.x, g.y, g.z, length(g));
    std::printf("lipschitz K = %.4f\nsafe step   = %.6f\n", k, s.distance / k);
    return 0;
  }

  if (args[0] == "probe") {
    if (args.size() < 4) { usage(); return 1; }
    const Vec3 p(std::atof(args[1].c_str()), std::atof(args[2].c_str()), std::atof(args[3].c_str()));
    const std::string scene_arg = args.size() > 4 ? args[4] : "0";
    SceneParams params;
    if (!scene_from_arg(scene_arg, 0, &params)) {
      std::printf("probe: cannot load %s\n", scene_arg.c_str());
      return 1;
    }
    const auto scene = build_scene(params);
    const SurfaceAttributes a = analyse_surface(*scene, p);
    std::printf("surface point = (%.6f, %.6f, %.6f)  residual f = %+.6f\n", a.position.x,
                a.position.y, a.position.z, a.distance);
    std::printf("normal        = (%+.4f, %+.4f, %+.4f)\n", a.normal.x, a.normal.y, a.normal.z);
    std::printf("material      = %d   source = %d\n", a.material, a.source);
    std::printf("thickness     : normal_exit = %.6f (%s), min_exit = %.6f, medial_2f = %.6f\n",
                a.thickness.normal_exit, a.thickness.normal_resolved ? "resolved" : "unknown",
                a.thickness.min_exit, a.thickness.medial_2f);
    std::printf("                coverage = %.2f (%d/%d), status = %s, feature_radius = %.6f\n",
                a.thickness.coverage, a.thickness.resolved, a.thickness.tested,
                probe_status_name(a.thickness.status), a.local_feature_radius);
    std::printf("overhang      = %.2f deg%s\n", a.overhang_deg,
                a.overhang_candidate ? "  (support candidate)" : "");
    return 0;
  }

  if (args[0] == "heatmap") {
    if (args.size() < 2) { usage(); return 1; }
    const std::string prefix = args[1];
    const std::string scene_arg = args.size() > 2 ? args[2] : "1";
    const int resolution = args.size() > 3 ? std::atoi(args[3].c_str()) : 128;
    const std::string metric_name = args.size() > 4 ? args[4] : "normal";

    HeatmapOptions options;
    if (metric_name == "medial") {
      options.metric = HeatmapMetric::kThicknessMedial;
    } else if (metric_name == "normal") {
      options.metric = HeatmapMetric::kThicknessNormal;
    } else if (metric_name == "exit") {
      options.metric = HeatmapMetric::kThicknessExit;
    } else if (metric_name == "overhang") {
      options.metric = HeatmapMetric::kOverhang;
    } else if (metric_name == "material") {
      options.metric = HeatmapMetric::kMaterial;
    } else {
      std::printf("unknown heatmap metric: %s\n", metric_name.c_str());
      usage();
      return 1;
    }
    if (args.size() > 5) options.thin_threshold = static_cast<float>(std::atof(args[5].c_str()));

    SceneParams params;
    if (!scene_from_arg(scene_arg, 1, &params)) {
      std::printf("heatmap: cannot load %s\n", scene_arg.c_str());
      return 1;
    }
    const auto scene = build_scene(params);
    const Mesh mesh = surface_nets(*scene, scene_bounds(params), resolution);
    std::printf("heatmap %s: %zu vertices, %zu triangles, metric=%s\n", prefix.c_str(),
                mesh.vertex_count(), mesh.triangle_count(), heatmap_metric_name(options.metric));

    const auto t0 = std::chrono::steady_clock::now();
    const auto vertices = evaluate_mesh_heatmap(*scene, mesh, options);
    const auto t1 = std::chrono::steady_clock::now();
    const HeatmapSummary summary = summarise_heatmap(mesh, vertices, options);
    const bool ok = write_heatmap_bundle(prefix, mesh, vertices, summary, options);
    const auto t2 = std::chrono::steady_clock::now();
    const double analyse_ms =
        std::chrono::duration<double, std::milli>(t1 - t0).count();
    const double write_ms =
        std::chrono::duration<double, std::milli>(t2 - t1).count();

    std::printf("known %d, unknown %d, mean coverage %.2f\n", summary.known, summary.unknown,
                summary.mean_coverage);
    std::printf("min %.6f, median %.6f, max %.6f\n", summary.min_value, summary.median_value,
                summary.max_value);
    if (options.thin_threshold > 0.0f && summary.known_area > 0.0f) {
      std::printf("below threshold %.2f%% of known area\n",
                  100.0f * summary.below_threshold_area / summary.known_area);
    }
    std::printf("analysis %.1f ms, write %.1f ms, %s\n", analyse_ms, write_ms,
                ok ? "ok" : "FAILED");
    std::printf("wrote %s.ply/.obj/.mtl/.bmp/.csv/_summary.txt/.html\n", prefix.c_str());
    std::printf("quick look: %s.html or %s.bmp; 3D: open %s.ply in MeshLab/Blender\n",
                prefix.c_str(), prefix.c_str(), prefix.c_str());
    return ok ? 0 : 1;
  }

  if (args[0] == "dataset") {
    if (args.size() < 3) { usage(); return 1; }
    const std::string prefix = args[1];
    const std::string scene_arg = args[2];
    const int resolution = args.size() > 3 ? std::atoi(args[3].c_str()) : 96;
    const std::size_t uniform_n =
        args.size() > 4 ? static_cast<std::size_t>(std::strtoull(args[4].c_str(), nullptr, 10))
                        : 100000u;
    const std::size_t near_n =
        args.size() > 5 ? static_cast<std::size_t>(std::strtoull(args[5].c_str(), nullptr, 10))
                        : 60000u;
    const unsigned seed =
        args.size() > 6 ? static_cast<unsigned>(std::atoi(args[6].c_str())) : 1u;

    SceneParams params;
    std::string label;
    const bool is_json =
        scene_arg.size() > 5 && scene_arg.compare(scene_arg.size() - 5, 5, ".json") == 0;
    if (is_json) {
      if (!load_scene(scene_arg, &params)) {
        std::printf("dataset: cannot load %s\n", scene_arg.c_str());
        return 1;
      }
      label = std::filesystem::path(scene_arg).filename().string();
    } else {
      params = params_for(std::atoi(scene_arg.c_str()));
      label = "preset:" + scene_arg;
    }

    const auto scene = build_scene(params);
    const Aabb bounds = scene_bounds(params);

    DatasetOptions options;
    options.resolution = resolution;
    options.uniform_samples = uniform_n;
    options.near_surface_samples = near_n;
    options.seed = seed;

    DatasetResult r;
    const bool ok = write_dataset(prefix, *scene, bounds, label, options, &r);
    {
      std::ofstream scene_out(prefix + "_scene.json");
      if (scene_out) scene_out << scene_to_json(params);
    }
    std::printf("dataset %s (%s): %s\n", prefix.c_str(), label.c_str(), ok ? "ok" : "FAILED");
    std::printf("  surface  : %zu vertices, %zu triangles, %zu known thickness, mean %.4f\n",
                r.surface_vertices, r.triangles, r.known_thickness, r.mean_thickness);
    std::printf("  volume   : %zu points (uniform + surface + near-surface)\n", r.volume_points);
    std::printf("  timings  : mesh %.0f ms, surface %.0f ms, volume %.0f ms, write %.0f ms\n",
                r.mesh_ms, r.surface_ms, r.volume_ms, r.write_ms);
    std::printf("  wrote    %s_surface.csv, %s_volume.csv, %s_mesh.obj, %s_scene.json, %s_dataset.json\n",
                prefix.c_str(), prefix.c_str(), prefix.c_str(), prefix.c_str(), prefix.c_str());
    return ok ? 0 : 1;
  }

  if (args[0] == "report") {
    if (args.size() < 2) { usage(); return 1; }
    const std::string prefix = args[1];
    const std::string scene_arg = args.size() > 2 ? args[2] : "1";
    const int resolution = args.size() > 3 ? std::atoi(args[3].c_str()) : 96;

    SceneParams params;
    if (!scene_from_arg(scene_arg, 1, &params)) {
      std::printf("report: cannot load %s\n", scene_arg.c_str());
      return 1;
    }
    const auto scene = build_scene(params);
    const Mesh mesh = surface_nets(*scene, scene_bounds(params), resolution);
    const MeshReport r = make_mesh_report(mesh);

    std::printf("%s", mesh_report_to_text(r).c_str());
    const bool ok = write_mesh_report(prefix, r);
    std::printf("wrote %s_report.txt + .json: %s\n", prefix.c_str(), ok ? "ok" : "FAILED");
    return (r.exportable() && ok) ? 0 : 1;
  }

  if (args[0] == "histogram") {
    if (args.size() < 2) { usage(); return 1; }
    const std::string prefix = args[1];
    const std::string scene_arg = args.size() > 2 ? args[2] : "1";
    FeatureHistogramOptions opt;
    if (args.size() > 3) opt.resolution = std::atoi(args[3].c_str());
    if (args.size() > 4) opt.max_feature = static_cast<float>(std::atof(args[4].c_str()));

    SceneParams params;
    if (!scene_from_arg(scene_arg, 1, &params)) {
      std::printf("histogram: cannot load %s\n", scene_arg.c_str());
      return 1;
    }
    const auto scene = build_scene(params);
    const Aabb box = scene_bounds(params);

    const auto t0 = std::chrono::steady_clock::now();
    const FeatureHistogram h = sample_feature_histogram(*scene, box, opt);
    const auto t1 = std::chrono::steady_clock::now();
    const bool ok = write_feature_histogram(prefix, h, opt);
    const double ms = std::chrono::duration<double, std::milli>(t1 - t0).count();

    std::printf("histogram %s: %d^3 grid, %lld inside / %lld (%.1f%%)\n", prefix.c_str(),
                opt.resolution, h.inside_samples, h.total_samples, 100.0f * h.inside_fraction);
    std::printf("  2|f|  min %.4f  mean %.4f  max %.4f   solid volume ~ %.5f\n", h.min_feature,
                h.mean_feature, h.max_feature, h.solid_volume);
    for (float t : {0.05f, 0.10f, 0.20f, 0.50f}) {
      std::printf("  below %.2f: %.2f%% of interior\n", t, 100.0f * feature_fraction_below(h, t));
    }
    std::printf("  wrote %s_histogram.csv + .txt (%.1f ms): %s\n", prefix.c_str(), ms,
                ok ? "ok" : "FAILED");
    return ok ? 0 : 1;
  }

  if (args[0] == "opening") {
    if (args.size() < 2) { usage(); return 1; }
    const std::string prefix = args[1];
    const std::string scene_arg = args.size() > 2 ? args[2] : "1";
    const int resolution = args.size() > 3 ? std::atoi(args[3].c_str()) : 64;
    std::vector<float> radii;
    for (std::size_t i = 4; i < args.size(); ++i)
      radii.push_back(static_cast<float>(std::atof(args[i].c_str())));
    if (radii.empty()) radii = {0.05f, 0.10f, 0.15f, 0.20f, 0.30f, 0.50f};

    SceneParams params;
    if (!scene_from_arg(scene_arg, 1, &params)) {
      std::printf("opening: cannot load %s\n", scene_arg.c_str());
      return 1;
    }
    const auto scene = build_scene(params);
    const Aabb box = scene_bounds(params);
    OpeningVolumeOptions opt;
    opt.resolution = resolution;

    std::vector<OpeningVolumeResult> results;
    const auto t0 = std::chrono::steady_clock::now();
    for (float rad : radii) results.push_back(opening_volume(*scene, box, rad, opt));
    const auto t1 = std::chrono::steady_clock::now();
    const bool ok = write_opening_sweep(prefix, results, opt);

    std::printf("opening %s: %d radii, resolution %d^3 (%.1f ms)\n", prefix.c_str(),
                (int)radii.size(), resolution,
                std::chrono::duration<double, std::milli>(t1 - t0).count());
    std::printf("  radius  removed_frac  opened / original\n");
    for (const auto& r : results)
      std::printf("  %6.3f   %10.2f%%   %9.6f / %9.6f%s\n", r.radius,
                  100.0f * r.removed_fraction, r.opened_volume, r.original_volume,
                  r.eroded_set_empty ? "  (eroded empty)" : "");
    std::printf("  wrote %s_opening.csv + .txt: %s\n", prefix.c_str(), ok ? "ok" : "FAILED");
    return ok ? 0 : 1;
  }

  if (args[0] == "bundle") {
    if (args.size() < 2) { usage(); return 1; }
    const std::string prefix = args[1];
    const std::string scene_arg = args.size() > 2 ? args[2] : "1";
    const int resolution = args.size() > 3 ? std::atoi(args[3].c_str()) : 96;

    SceneParams params;
    if (!scene_from_arg(scene_arg, 1, &params)) {
      std::printf("bundle: cannot load %s\n", scene_arg.c_str());
      return 1;
    }
    const auto scene = build_scene(params);
    const Aabb box = scene_bounds(params);
    const Mesh mesh = surface_nets(*scene, box, resolution);

    bool ok = true;
    ok &= write_mesh_report(prefix, make_mesh_report(mesh));

    FeatureHistogramOptions hopt;
    hopt.resolution = resolution;
    const FeatureHistogram hist = sample_feature_histogram(*scene, box, hopt);
    ok &= write_feature_histogram(prefix, hist, hopt);

    OpeningVolumeOptions oopt;
    oopt.resolution = 64;
    const std::vector<float> radii = {0.05f, 0.10f, 0.15f, 0.20f, 0.30f, 0.50f};
    std::vector<OpeningVolumeResult> sweep;
    for (float r : radii) sweep.push_back(opening_volume(*scene, box, r, oopt));
    ok &= write_opening_sweep(prefix, sweep, oopt);

    HeatmapOptions hmopt;
    hmopt.metric = HeatmapMetric::kThicknessNormal;
    const auto vertices = evaluate_mesh_heatmap(*scene, mesh, hmopt);
    const HeatmapSummary summary = summarise_heatmap(mesh, vertices, hmopt);
    ok &= write_heatmap_bundle(prefix, mesh, vertices, summary, hmopt);

    std::ofstream manifest(prefix + "_bundle.txt");
    manifest << "PrintSDF verification bundle\n";
    manifest << "scene " << scene_arg << "  mesh resolution " << resolution << "^3\n";
    manifest << "produced files (prefix = " << prefix << "):\n";
    for (const char* s : {"_report.txt", "_report.json", "_histogram.csv", "_histogram.txt",
                          "_opening.csv", "_opening.txt", ".ply", ".obj", ".mtl", ".bmp",
                          ".csv", "_summary.txt", ".html", "_bundle.txt"}) {
      manifest << "  " << prefix << s << '\n';
    }
    ok &= static_cast<bool>(manifest);
    manifest.close();

    std::printf("bundle %s: scene %s, %zu verts -> %s\n", prefix.c_str(), scene_arg.c_str(),
                mesh.vertex_count(), ok ? "ok" : "FAILED");
    std::printf("  report + histogram + opening sweep + heatmap(normal) + manifest\n");
    std::printf("  quick look: %s.html or %s.bmp; 3D: open %s.ply in MeshLab/Blender\n",
                prefix.c_str(), prefix.c_str(), prefix.c_str());
    return ok ? 0 : 1;
  }

  if (args[0] == "json") {
    const int preset = args.size() > 1 ? std::atoi(args[1].c_str()) : 0;
    std::printf("%s\n", scene_to_json(params_for(preset)).c_str());
    return 0;
  }

  if (args[0] == "save") {
    if (args.size() < 2) { usage(); return 1; }
    const int preset = args.size() > 2 ? std::atoi(args[2].c_str()) : 0;
    const bool ok = save_scene(args[1], params_for(preset));
    std::printf("save %s (preset %d): %s\n", args[1].c_str(), preset, ok ? "ok" : "FAILED");
    return ok ? 0 : 1;
  }

  if (args[0] == "load") {
    if (args.size() < 2) { usage(); return 1; }
    SceneParams p;
    if (!load_scene(args[1], &p)) { std::printf("load %s: FAILED\n", args[1].c_str()); return 1; }
    std::printf("load %s: ok preset=%d mode=%d r=%.3f k=%.3f\n", args[1].c_str(), p.preset, p.mode,
                p.sphere_radius, p.blend_k);
    return 0;
  }

  if (args[0] == "export") {
    if (args.size() < 2) { usage(); return 1; }
    const int res = args.size() > 2 ? std::atoi(args[2].c_str()) : 64;
    const std::string scene_arg = args.size() > 3 ? args[3] : "0";
    SceneParams params;
    if (!scene_from_arg(scene_arg, 0, &params)) {
      std::printf("export: cannot load %s\n", scene_arg.c_str());
      return 1;
    }
    return do_export(args[1], res, params, scene_arg);
  }

  if (args[0] == "sculpt-demo") {
    const std::string path = args.size() > 1 ? args[1] : "sculpt_demo.obj";
    const int res = args.size() > 2 ? std::atoi(args[2].c_str()) : 96;
    return do_sculpt_demo(path, res);
  }

  if (args[0] == "stroke-sim") {
    const std::string path = args.size() > 1 ? args[1] : "stroke_sim.obj";
    const int res = args.size() > 2 ? std::atoi(args[2].c_str()) : 96;
    return do_stroke_sim(path, res);
  }

  if (args[0] == "stages") {
    const std::string prefix = args.size() > 1 ? args[1] : "stage_";
    const int w = args.size() > 3 ? std::atoi(args[2].c_str()) : 480;
    const int h = args.size() > 3 ? std::atoi(args[3].c_str()) : 360;
    return do_stages(prefix, w, h);
  }

  if (args[0] == "brush-shapes") {
    const std::string prefix = args.size() > 1 ? args[1] : "brush_";
    const int res = args.size() > 2 ? std::atoi(args[2].c_str()) : 96;
    return do_brush_shapes(prefix, res);
  }
  if (args[0] == "clay-demo") {
    const std::string path = args.size() > 1 ? args[1] : "clay.obj";
    const int res = args.size() > 2 ? std::atoi(args[2].c_str()) : 96;
    return do_clay_demo(path, res);
  }

  if (args[0] == "shape-plaque") {
    const int res = args.size() > 3 ? std::atoi(args[3].c_str()) : 128;
    return do_shape_plaque(args.size() > 1 ? args[1] : "shape_plaque.ppm",
                           args.size() > 2 ? args[2] : "shape_plaque.obj", res);
  }
  if (args[0] == "feel-plaque") {
    const int res = args.size() > 3 ? std::atoi(args[3].c_str()) : 128;
    return do_feel_plaque(args.size() > 1 ? args[1] : "feel_plaque.ppm",
                          args.size() > 2 ? args[2] : "feel_plaque.obj", res);
  }

  if (args[0] == "painter-demo") {
    const std::string prefix = args.size() > 1 ? args[1] : "painter_";
    const int res = args.size() > 2 ? std::atoi(args[2].c_str()) : 96;
    return do_painter_demo(prefix, res);
  }

  if (args[0] == "story") {
    const std::string dir = args.size() > 1 ? args[1] : "story_out";
    const int res = args.size() > 2 ? std::atoi(args[2].c_str()) : 128;
    const int w = args.size() > 3 ? std::atoi(args[3].c_str()) : 720;
    const int h = args.size() > 4 ? std::atoi(args[4].c_str()) : 540;
    return do_story(dir, res, w, h);
  }

  if (args[0] == "validate") {
    if (args.size() < 2) { std::printf("usage: printsdf_cli validate <file.obj|file.stl>\n"); return 1; }
    return do_validate(args[1]);
  }

  if (args[0] == "selftest") return do_selftest();

  usage();
  return 1;
}
