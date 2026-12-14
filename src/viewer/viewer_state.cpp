#include "viewer/viewer_state.h"
#include "printsdf/mesh.h"
#include "printsdf/mesh_field.h"
#include <algorithm>
#include <cmath>

namespace printsdf {
namespace fs = std::filesystem;
SceneParams ViewerState::effective() const {
  SceneParams scene = params;
  if (builder.active()) {
    scene.strokes.push_back(builder.stroke());
    if (scene.symmetry) scene.strokes.push_back(mirror_x(builder.stroke()));
  }
  return scene;
}
void ViewerState::remember() {
  if (undo.size() == 64) undo.erase(undo.begin());
  undo.push_back(params);
  redo.clear();
}
bool ViewerState::pick(float x, float y, Vec3& p, Vec3& n) const {
  if (!(x >= 0 && x < canvas_w && y >= 0 && y < canvas_h)) return false;
  const auto cam = camera();
  const auto dir = camera_ray(cam, canvas_w, canvas_h, std::floor(x) + 0.5f, std::floor(y) + 0.5f);
  float t;
  // Anchor a continuous stroke to the pre-drag surface, not to its own growing tip.
  if (!raycast(*build_scene(params), cam.eye, dir, 20, &t, &n)) return false;
  p = cam.eye + dir * t;
  return true;
}
bool ViewerState::paint(float x, float y, bool invert) {
  Vec3 p, n;
  if (!editing() || !pick(x, y, p, n)) return false;
  if (builder.active()) return builder.add(p, n);
  auto opts = brush;
  if (invert) opts.kind = 1 - opts.kind;
  const auto cam = camera();
  opts.view_w = normalize(cam.target - cam.eye);
  opts.view_u = normalize(cross(opts.view_w, cam.up));
  opts.view_v = cross(opts.view_u, opts.view_w);
  builder.begin(p, n, opts);
  return true;
}
void ViewerState::finish() {
  if (!builder.active()) return;
  remember();
  auto stroke = builder.finish();
  params.strokes.push_back(stroke);
  if (params.symmetry) params.strokes.push_back(mirror_x(stroke));
}
void ViewerState::key(char k, bool ctrl) {
  if (builder.active()) {
    if (k == 'z') builder.cancel();
    return;
  }
  if (k == '0' || (!editing() && k >= '1' && k <= '6')) {
    remember();
    params.preset = k - '0';
    params.strokes.clear();
    params.import_path.clear();
    return;
  }
  switch (k) {
    case '\t':
      sculpt = !sculpt;
      break;
    case 't':
      heat.mode = Mode((int(heat.mode) + 1) % 3);
      break;
    case 'n':
      heat.mode = Mode::Normal;
      break;
    case '-':
    case '=': {
      const int sign = k == '-' ? -1 : 1;
      if (heat.mode == Mode::Thickness)
        heat.thin = std::clamp(std::round(heat.thin * 100) + sign, 1.f, 400.f) / 100.f;
      if (heat.mode == Mode::Overhang) heat.angle = std::clamp(heat.angle + 5 * sign, 0.f, 90.f);
      break;
    }
    case '1':
      brush.kind = 0;
      break;
    case '2':
      brush.kind = 1;
      break;
    case '3':
      brush.shape = (brush.shape + 1) % int(BrushShape::kCount);
      break;
    case '4':
      brush.style = (brush.style + 1) % int(BrushStyle::kCount);
      break;
    case '[':
    case ']':
      brush.radius = std::clamp(brush.radius + (k == '[' ? -0.02f : 0.02f), 0.04f, 0.6f);
      break;
    case ',':
    case '.':
      brush.blend = std::clamp(brush.blend + (k == ',' ? -0.01f : 0.01f), 0.005f, 0.30f);
      break;
    case 'v':
      brush.space = 1 - brush.space;
      break;
    case 'm':
      params.symmetry = !params.symmetry;
      break;
    case 'b':
      remember();
      params.mode = (params.mode + 1) % 4;
      break;
    case 'h':
      help = !help;
      break;
    case 'x':
      if (!params.strokes.empty()) {
        remember();
        params.strokes.clear();
      }
      break;
    case 'z':
      if (!undo.empty()) {
        redo.push_back(params);
        params = undo.back();
        undo.pop_back();
      }
      break;
    case 'y':
      if (ctrl && !redo.empty()) {
        undo.push_back(params);
        params = redo.back();
        redo.pop_back();
      }
      break;
  }
}
bool ViewerState::save(const fs::path& dir, bool overwrite) const {
  auto path = dir / "scene.json";
  return (overwrite || !fs::exists(path)) && save_scene(path.string(), params);
}
bool ViewerState::load(const fs::path& dir) {
  SceneParams loaded;
  if (!load_scene((dir / "scene.json").string(), &loaded) || loaded.preset < 0 || loaded.preset > 6)
    return false;
  cancel();
  remember();
  params = loaded;
  if (!params.import_path.empty() && !registered_mesh_field(params.import_path))
    build_mesh_field(params.import_path);  // re-registers; a broken path keeps the empty base
  return true;
}

bool ViewerState::import_model(const std::string& path) {
  if (builder.active()) return false;
  NodePtr field = registered_mesh_field(path);
  if (!field) field = build_mesh_field(path);
  if (!field) return false;
  remember();
  cancel();
  params.strokes.clear();
  params.preset = 0;
  params.import_path = path;
  return true;
}
bool ViewerState::export_mesh(const fs::path& dir, bool overwrite) const {
  auto obj = dir / "out.obj", stl = dir / "out.stl";
  if (!overwrite && (fs::exists(obj) || fs::exists(stl))) return false;
  auto scene = effective();
  auto mesh = surface_nets(*build_scene(scene), scene_bounds(scene), 96);
  return !mesh.triangles.empty() && write_obj(obj.string(), mesh) && write_stl(stl.string(), mesh);
}
}  // namespace printsdf
