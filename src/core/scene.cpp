#include "printsdf/scene.h"

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <limits>
#include <sstream>
#include <cstddef>
#include <memory>
#include <string>
#include <vector>

#include "printsdf/json_value.h"
#include "printsdf/mesh_field.h"
#include "printsdf/ops.h"
#include "printsdf/primitives.h"

namespace printsdf {

const char* preset_name(Preset preset) {
  switch (preset) {
    case Preset::kSphere: return "sphere";
    case Preset::kBox: return "box";
    case Preset::kDumbbell: return "dumbbell";
    case Preset::kCup: return "cup";
    case Preset::kThinShell: return "thin shell (cut)";
    case Preset::kBridge: return "bridge";
    default: return "?";
  }
}

const char* brush_shape_name(BrushShape shape) {
  switch (shape) {
    case BrushShape::kBall: return "ball";
    case BrushShape::kBox: return "box";
    case BrushShape::kPlate: return "plate";
    case BrushShape::kRod: return "rod";
    case BrushShape::kCone: return "cone";
    case BrushShape::kPill: return "pill";
    default: return "?";
  }
}

const char* brush_style_name(BrushStyle style) {
  switch (style) {
    case BrushStyle::kBoolean: return "boolean";
    case BrushStyle::kClayLinear: return "clay";
    case BrushStyle::kClayDome: return "clay-dome";
    case BrushStyle::kClayPlateau: return "clay-plateau";
    case BrushStyle::kClaySpike: return "clay-spike";
    default: return "?";
  }
}

const char* brush_space_name(BrushSpace space) {
  switch (space) {
    case BrushSpace::kSurface: return "surface";
    case BrushSpace::kView: return "view";
    default: return "?";
  }
}

Stroke mirror_x(const Stroke& s) {
  Stroke m = s;
  for (Vec3& p : m.path) p.x = -p.x;
  for (Vec3& n : m.normals) n.x = -n.x;
  m.view_u.x = -m.view_u.x;
  m.view_v.x = -m.view_v.x;
  m.view_w.x = -m.view_w.x;
  return m;
}

NodePtr build_preset(Preset preset) {
  switch (preset) {
    case Preset::kSphere:
      return std::make_shared<Sphere>(0.60f);
    case Preset::kBox:
      return std::make_shared<Box>(Vec3(0.50f, 0.35f, 0.40f));
    case Preset::kDumbbell: {
      auto left = std::make_shared<Translate>(std::make_shared<Sphere>(0.26f), Vec3(-0.46f, 0, 0));
      auto bar = std::make_shared<Box>(Vec3(0.34f, 0.075f, 0.075f));
      auto right = std::make_shared<Translate>(std::make_shared<Sphere>(0.26f), Vec3(0.46f, 0, 0));
      return std::make_shared<Union>(std::vector<NodePtr>{left, bar, right});
    }
    case Preset::kCup: {
      auto outer = std::make_shared<Sphere>(0.55f);
      auto inner = std::make_shared<Translate>(std::make_shared<Sphere>(0.42f), Vec3(0, 0.18f, 0));
      return std::make_shared<SmoothSubtraction>(outer, inner, 0.10f);
    }
    case Preset::kThinShell: {
      auto outer = std::make_shared<Sphere>(0.60f);
      auto inner = std::make_shared<Sphere>(0.55f);
      auto shell = std::make_shared<Subtraction>(outer, inner);
      auto cutter = std::make_shared<Plane>(Vec3(0.0f, -1.0f, 0.0f), 0.0f);
      return std::make_shared<Subtraction>(shell, cutter);
    }
    case Preset::kBridge: {
      auto pl = std::make_shared<Translate>(std::make_shared<Box>(Vec3(0.09f, 0.20f, 0.09f)), Vec3(-0.42f, 0.20f, 0));
      auto pr = std::make_shared<Translate>(std::make_shared<Box>(Vec3(0.09f, 0.20f, 0.09f)), Vec3(0.42f, 0.20f, 0));
      auto deck = std::make_shared<Translate>(std::make_shared<Box>(Vec3(0.55f, 0.06f, 0.30f)), Vec3(0, 0.44f, 0));
      return std::make_shared<Union>(std::vector<NodePtr>{pl, pr, deck});
    }
    default:
      return std::make_shared<Sphere>(0.6f);
  }
}

Aabb preset_bounds(Preset preset) {
  switch (preset) {
    case Preset::kSphere: return {Vec3(-0.62f, -0.62f, -0.62f), Vec3(0.62f, 0.62f, 0.62f)};
    case Preset::kBox: return {Vec3(-0.52f, -0.37f, -0.42f), Vec3(0.52f, 0.37f, 0.42f)};
    case Preset::kDumbbell: return {Vec3(-0.74f, -0.28f, -0.28f), Vec3(0.74f, 0.28f, 0.28f)};
    case Preset::kCup: return {Vec3(-0.57f, -0.57f, -0.57f), Vec3(0.57f, 0.57f, 0.57f)};
    case Preset::kThinShell: return {Vec3(-0.62f, -0.62f, -0.62f), Vec3(0.62f, 0.62f, 0.62f)};
    case Preset::kBridge: return {Vec3(-0.57f, -0.03f, -0.32f), Vec3(0.57f, 0.52f, 0.32f)};
    default: return {Vec3(-1, -1, -1), Vec3(1, 1, 1)};
  }
}

std::size_t SceneParams::add_count() const {
  return static_cast<std::size_t>(std::count_if(strokes.begin(), strokes.end(),
                                                [](const Stroke& s) { return s.kind == 0; }));
}

std::size_t SceneParams::carve_count() const {
  return static_cast<std::size_t>(std::count_if(strokes.begin(), strokes.end(),
                                                [](const Stroke& s) { return s.kind != 0; }));
}

std::size_t SceneParams::clay_count() const {
  return static_cast<std::size_t>(std::count_if(strokes.begin(), strokes.end(),
                                                [](const Stroke& s) { return s.style == 1; }));
}

std::size_t SceneParams::segment_count() const {
  std::size_t n = 0;
  for (const Stroke& s : strokes) n += s.path.size() > 1 ? s.path.size() - 1 : 1;
  return n;
}

namespace {

Vec3 read_vec3(const JValue* v, const Vec3& fallback) {
  if (!v || v->type != JValue::Type::kArray || v->array.size() != 3) return fallback;
  return Vec3(static_cast<float>(v->array[0].number_or(0.0)),
              static_cast<float>(v->array[1].number_or(0.0)),
              static_cast<float>(v->array[2].number_or(0.0)));
}

NodePtr balanced_union(const std::vector<NodePtr>& input) {
  if (input.empty()) return nullptr;
  if (input.size() == 1) return input.front();
  std::vector<NodePtr> level = input;
  while (level.size() > 1) {
    std::vector<NodePtr> next;
    next.reserve((level.size() + 1) / 2);
    for (std::size_t i = 0; i < level.size(); i += 2) {
      if (i + 1 < level.size()) {
        next.push_back(std::make_shared<Union>(std::vector<NodePtr>{level[i], level[i + 1]}));
      } else {
        next.push_back(level[i]);
      }
    }
    level.swap(next);
  }
  return level.front();
}

}  // namespace

NodePtr build_base(const SceneParams& p) {
  if (!p.import_path.empty()) {
    NodePtr field = registered_mesh_field(p.import_path);
    if (!field) field = build_mesh_field(p.import_path);  // CLI / reload path: convert on demand
    if (field) return field;                              // fall through on failure
  }
  if (p.preset >= 1 && p.preset <= static_cast<int>(Preset::kCount)) {
    return build_preset(static_cast<Preset>(p.preset - 1));
  }
  auto sphere = std::make_shared<Sphere>(p.sphere_radius);
  auto box = std::make_shared<Box>(Vec3(p.box_half, p.box_height, p.box_half));
  switch (p.mode) {
    case 0: return std::make_shared<Union>(std::vector<NodePtr>{sphere, box});
    case 2: return std::make_shared<Subtraction>(box, sphere);
    case 3: return sphere;
    default:
      return std::make_shared<SmoothUnion>(sphere, box, p.blend_k > 0.001f ? p.blend_k : 0.001f);
  }
}

namespace {

// True when the path deviates from a straight line by less than `tolerance`.
bool nearly_straight(const Stroke& s, float tolerance, Vec3* dir, float* span, Vec3* mid) {
  const Vec3 first = s.path.front();
  const Vec3 last = s.path.back();
  const float total = length(last - first);
  if (total < 1e-4f) return false;
  const Vec3 d = (last - first) * (1.0f / total);
  float max_dev = 0.0f;
  for (const Vec3& q : s.path) {
    const Vec3 v = q - first;
    max_dev = (std::max)(max_dev, length(v - d * dot(v, d)));
  }
  if (max_dev > tolerance) return false;
  *dir = d;
  *span = total;
  *mid = (first + last) * 0.5f;
  return true;
}

// Average surface normal of a segment (falls back to the radial direction).
Vec3 stroke_normal(const Stroke& s, std::size_t i0, std::size_t i1) {
  if (s.normals.size() != s.path.size()) {
    const Vec3 mid = (s.path[i0] + s.path[i1]) * 0.5f;
    return length(mid) > 1e-5f ? normalize(mid) : Vec3(0, 1, 0);
  }
  Vec3 n = s.normals[i0] + s.normals[i1];
  return length(n) > 1e-5f ? normalize(n) : Vec3(0, 1, 0);
}

// Sequential narrow smooth union: welds overlapping pieces without visible seams.
NodePtr weld_chain(const std::vector<NodePtr>& pieces, float weld) {
  if (pieces.empty()) return nullptr;
  NodePtr chain = pieces.front();
  for (std::size_t i = 1; i < pieces.size(); ++i) {
    chain = std::make_shared<SmoothUnion>(chain, pieces[i], weld);
  }
  return chain;
}

}  // namespace

// A stroke becomes a swept shape:
//   ball (and pill in surface space) -> capsule chain
//   cone                            -> tapered round-cone chain
//   box / plate / rod               -> oriented boxes (broad > one per segment, or one if straight)
//   pill in view space              -> a 2D capsule footprint intersected with a depth slab
NodePtr build_stroke_node(const Stroke& s) {
  if (s.path.empty()) return nullptr;
  if (s.path.size() == 1) {
    return std::make_shared<Translate>(std::make_shared<Sphere>(s.radius), s.path[0]);
  }

  const BrushShape shape = static_cast<BrushShape>(s.shape);
  const bool view = (s.space == static_cast<int>(BrushSpace::kView));
  const Vec3 depth = view && length(s.view_w) > 1e-5f ? normalize(s.view_w) : Vec3(0, 1, 0);
  const float r = s.radius;

  // ---- round sweeps -------------------------------------------------------
  if (shape == BrushShape::kBall || (shape == BrushShape::kPill && !view)) {
    std::vector<NodePtr> segments;
    segments.reserve(s.path.size() - 1);
    for (std::size_t i = 0; i + 1 < s.path.size(); ++i) {
      segments.push_back(std::make_shared<Capsule>(s.path[i], s.path[i + 1], r));
    }
    return balanced_union(segments);
  }

  if (shape == BrushShape::kCone) {
    std::vector<NodePtr> segments;
    const float n = static_cast<float>(s.path.size() - 1);
    for (std::size_t i = 0; i + 1 < s.path.size(); ++i) {
      const float ta = 1.0f - 0.65f * (static_cast<float>(i) / n);
      const float tb = 1.0f - 0.65f * (static_cast<float>(i + 1) / n);
      segments.push_back(std::make_shared<RoundCone>(s.path[i], s.path[i + 1], r * ta, r * tb));
    }
    return balanced_union(segments);
  }

  // ---- view-space pill: extrude a 2D round footprint along the view axis ----
  if (shape == BrushShape::kPill && view) {
    // Rounded rim: a hard slab cut leaves creases that the dual-grid mesher turns into
    // non-manifold edges, so the slab is shrunk and then rounded (spherical offset).
    const float half_depth = 0.45f * r;
    auto make_pill = [&](const Vec3& a, const Vec3& b) {
      const Vec3 mid = (a + b) * 0.5f;
      const float d = dot(mid, depth);
      auto footprint = std::make_shared<Capsule>(a, b, r);
      auto slab = std::make_shared<Slab>(depth, d - half_depth, d + half_depth);
      // smooth intersection -> rounded rim; a hard cut leaves a crease the mesher cannot resolve
      return std::make_shared<SmoothIntersection>(footprint, slab, 0.20f * r);
    };
    Vec3 dir;
    float span;
    Vec3 mid;
    if (nearly_straight(s, 0.30f * r, &dir, &span, &mid)) {
      return make_pill(s.path.front(), s.path.back());
    }
    std::vector<NodePtr> pieces;
    pieces.reserve(s.path.size() - 1);
    for (std::size_t i = 0; i + 1 < s.path.size(); ++i) pieces.push_back(make_pill(s.path[i], s.path[i + 1]));
    return weld_chain(pieces, 0.25f * r);
  }

  // ---- oriented box sweeps: surface space (normal) or view space (camera) ----
  float thickness = 0.60f;  // half extent along the orientation axis (normal / view depth)
  float width = 0.60f;      // half extent across the stroke
  if (shape == BrushShape::kPlate) { thickness = view ? 0.15f : 0.18f; width = 0.75f; }
  if (shape == BrushShape::kRod) { thickness = view ? 0.15f : 0.18f; width = 0.18f; }

  auto oriented = [&](const Vec3& a, const Vec3& b, const Vec3& n) -> NodePtr {
    const Vec3 delta = b - a;
    const float seg_len = length(delta);
    if (seg_len < 1e-6f) return NodePtr();
    const Vec3 x = delta * (1.0f / seg_len);
    Vec3 y = n - x * dot(n, x);
    if (length(y) < 1e-4f) {
      y = cross(x, Vec3(0, 1, 0));
      if (length(y) < 1e-4f) y = cross(x, Vec3(1, 0, 0));
    }
    y = normalize(y);
    const Vec3 z = cross(x, y);
    const float round_r = (shape == BrushShape::kBox) ? 0.22f * r : 0.0f;
    NodePtr local = std::make_shared<Box>(
        Vec3(0.5f * seg_len + 0.45f * r, thickness * r, width * r));
    if (round_r > 0.0f) local = std::make_shared<Round>(local, round_r);
    return std::make_shared<Frame>(local, (a + b) * 0.5f, x, y, z);
  };

  Vec3 dir;
  float span;
  Vec3 mid;
  if (nearly_straight(s, 0.30f * r, &dir, &span, &mid)) {
    const Vec3 n = view ? depth : stroke_normal(s, 0, s.path.size() - 1);
    return oriented(s.path.front(), s.path.back(), n);
  }

  std::vector<NodePtr> pieces;
  pieces.reserve(s.path.size() - 1);
  for (std::size_t i = 0; i + 1 < s.path.size(); ++i) {
    const Vec3 n = view ? depth : stroke_normal(s, i, i + 1);
    NodePtr piece = oriented(s.path[i], s.path[i + 1], n);
    if (piece) pieces.push_back(piece);
  }
  if (pieces.empty()) return nullptr;
  return weld_chain(pieces, (shape == BrushShape::kBox) ? 0.40f * r : 0.25f * r);
}

NodePtr build_scene(const SceneParams& p) {
  // Base is material 0; boolean strokes are 1..N in scene order. Clay strokes act as a tool
  // and do not own surface, so they are not tagged.
  NodePtr node = std::make_shared<AttributeTag>(build_base(p), 0, 0);
  for (std::size_t i = 0; i < p.strokes.size(); ++i) {
    const Stroke& s = p.strokes[i];
    NodePtr stroke = build_stroke_node(s);
    if (!stroke) continue;
    if (s.style >= static_cast<int>(BrushStyle::kClayLinear)) {
      // Push the surface along its own normal: no boolean, no hard edge.
      // The style selects the radial profile (linear / dome / plateau / spike).
      const float amount = (s.kind == 0 ? 1.0f : -1.0f) * (0.60f * s.radius);
      const float falloff = (std::max)(1.5f * s.radius, 0.012f);
      const int profile = s.style - static_cast<int>(BrushStyle::kClayLinear);
      node = std::make_shared<Inflate>(node, stroke, amount, falloff, profile);
      continue;
    }
    const int id = static_cast<int>(i) + 1;
    stroke = std::make_shared<AttributeTag>(stroke, id, id);
    float k = s.blend > 0.0005f ? s.blend : 0.0005f;
    const BrushShape shape_k = static_cast<BrushShape>(s.shape);
    if (shape_k != BrushShape::kBall && shape_k != BrushShape::kCone) {
      k = (std::max)(k, 0.18f * s.radius);  // flat faces meeting a curved surface need a wider crease
    }
    if (s.kind == 0) {
      node = std::make_shared<SmoothUnion>(node, stroke, k);
    } else {
      node = std::make_shared<SmoothSubtraction>(node, stroke, k);
    }
  }
  return node;
}

Aabb scene_bounds(const SceneParams& p) {
  Aabb box = !p.import_path.empty()
                 ? (registered_mesh_field(p.import_path)
                        ? registered_mesh_field(p.import_path)->aabb()
                        : Aabb(Vec3(-0.62f, -0.62f, -0.62f), Vec3(0.62f, 0.62f, 0.62f)))
                 : ((p.preset >= 1 && p.preset <= static_cast<int>(Preset::kCount))
                 ? preset_bounds(static_cast<Preset>(p.preset - 1))
                 : Aabb(Vec3(-(std::max(p.sphere_radius, p.box_half) + p.blend_k + 0.05f),
                             -(std::max(p.sphere_radius, p.box_height) + p.blend_k + 0.05f),
                             -(std::max(p.sphere_radius, p.box_half) + p.blend_k + 0.05f)),
                         Vec3(std::max(p.sphere_radius, p.box_half) + p.blend_k + 0.05f,
                              std::max(p.sphere_radius, p.box_height) + p.blend_k + 0.05f,
                              std::max(p.sphere_radius, p.box_half) + p.blend_k + 0.05f)));
  for (const Stroke& s : p.strokes) {
    const float clay_out = (s.style >= static_cast<int>(BrushStyle::kClayLinear)) ? 0.60f * s.radius : 0.0f;
    const float r = s.radius + s.blend + clay_out;
    for (const Vec3& q : s.path) {
      box.expand(Aabb(Vec3(q.x - r, q.y - r, q.z - r), Vec3(q.x + r, q.y + r, q.z + r)));
    }
  }
  return box.expanded(0.02f);
}

std::string scene_to_json(const SceneParams& p) {
  std::ostringstream os;
  // Rounding a stroke can shift the sampling bounds for the entire exported mesh.
  os.precision(std::numeric_limits<float>::max_digits10);
  os << "{\n  \"version\": 4,\n  \"name\": \"interactive scene\",\n"
     << "  \"preset\": " << p.preset << ",\n"
     << "  \"preset_name\": \""
     << (p.preset >= 1 ? preset_name(static_cast<Preset>(p.preset - 1)) : "custom") << "\",\n"
     << "  \"mode\": " << p.mode << ",\n"
     << "  \"sphere_radius\": " << p.sphere_radius << ",\n"
     << "  \"box_half\": " << p.box_half << ",\n"
     << "  \"box_height\": " << p.box_height << ",\n"
     << "  \"blend_k\": " << p.blend_k << ",\n"
     << "  \"symmetry\": " << p.symmetry << ",\n";
  if (!p.import_path.empty()) {
    std::string escaped;
    escaped.reserve(p.import_path.size());
    for (const char c : p.import_path) {
      if (c == '\\' || c == '"') escaped += '\\';
      escaped += c;
    }
    os << "  \"import\": \"" << escaped << "\",\n";
  }
  os << "  \"strokes\": [\n";
  for (std::size_t i = 0; i < p.strokes.size(); ++i) {
    const Stroke& s = p.strokes[i];
    os << "    {\"kind\": " << s.kind << ", \"shape\": " << s.shape << ", \"style\": " << s.style
       << ", \"space\": " << s.space << ", \"radius\": " << s.radius
       << ", \"blend\": " << s.blend << ", \"view_w\": [" << s.view_w.x << ", " << s.view_w.y
       << ", " << s.view_w.z << "], \"view_u\": [" << s.view_u.x << ", " << s.view_u.y << ", "
       << s.view_u.z << "], \"view_v\": [" << s.view_v.x << ", " << s.view_v.y << ", "
       << s.view_v.z << "], \"path\": [";
    for (std::size_t j = 0; j < s.path.size(); ++j) {
      const Vec3& q = s.path[j];
      os << "[" << q.x << ", " << q.y << ", " << q.z << "]" << (j + 1 < s.path.size() ? ", " : "");
    }
    os << "]";
    if (!s.normals.empty()) {
      os << ", \"normals\": [";
      for (std::size_t j = 0; j < s.normals.size(); ++j) {
        const Vec3& q = s.normals[j];
        os << "[" << q.x << ", " << q.y << ", " << q.z << "]"
           << (j + 1 < s.normals.size() ? ", " : "");
      }
      os << "]";
    }
    os << "}" << (i + 1 < p.strokes.size() ? "," : "") << "\n";
  }
  os << "  ]\n}\n";
  return os.str();
}

bool scene_from_json(const std::string& text, SceneParams* p) {
  if (!p) return false;
  bool ok = false;
  const JValue root = parse_json(text, &ok);
  if (!ok || root.type != JValue::Type::kObject) return false;
  if (!root.find("mode") && !root.find("preset")) return false;

  p->preset = static_cast<int>(root.find("preset") ? root.find("preset")->number_or(0) : 0);
  p->mode = static_cast<int>(root.find("mode") ? root.find("mode")->number_or(1) : 1);
  auto num = [&](const char* key, float fallback) {
    const JValue* v = root.find(key);
    return v ? static_cast<float>(v->number_or(fallback)) : fallback;
  };
  p->sphere_radius = num("sphere_radius", p->sphere_radius);
  p->box_half = num("box_half", p->box_half);
  p->box_height = num("box_height", p->box_height);
  p->blend_k = num("blend_k", p->blend_k);
  p->symmetry = static_cast<int>(root.find("symmetry") ? root.find("symmetry")->number_or(0) : 0);
  p->import_path = root.find("import") ? root.find("import")->string_or("") : "";

  p->strokes.clear();
  const JValue* strokes = root.find("strokes");
  if (strokes && strokes->type == JValue::Type::kArray) {
    for (const JValue& item : strokes->array) {
      if (item.type != JValue::Type::kObject) continue;
      Stroke s;
      s.kind = static_cast<int>(item.find("kind") ? item.find("kind")->number_or(0) : 0);
      s.shape = static_cast<int>(item.find("shape") ? item.find("shape")->number_or(0) : 0);
      s.style = static_cast<int>(item.find("style") ? item.find("style")->number_or(0) : 0);
      s.space = static_cast<int>(item.find("space") ? item.find("space")->number_or(0) : 0);
      s.view_w = read_vec3(item.find("view_w"), Vec3(0, 0, 1));
      s.view_u = read_vec3(item.find("view_u"), Vec3(1, 0, 0));
      s.view_v = read_vec3(item.find("view_v"), Vec3(0, 1, 0));
      s.radius = static_cast<float>(item.find("radius") ? item.find("radius")->number_or(0.12) : 0.12);
      s.blend = static_cast<float>(item.find("blend") ? item.find("blend")->number_or(0.05) : 0.05);
      const JValue* path = item.find("path");
      if (path && path->type == JValue::Type::kArray) {
        for (const JValue& pt : path->array) s.path.push_back(read_vec3(&pt, Vec3(0, 0, 0)));
      } else {
        s.path.push_back(read_vec3(item.find("center"), Vec3(0, 0, 0)));
      }
      const JValue* normals = item.find("normals");
      if (normals && normals->type == JValue::Type::kArray) {
        for (const JValue& n : normals->array) s.normals.push_back(read_vec3(&n, Vec3(0, 1, 0)));
      }
      p->strokes.push_back(s);
    }
  }
  return true;
}

bool save_scene(const std::string& path, const SceneParams& params) {
  std::ofstream out(path);
  if (!out) return false;
  out << scene_to_json(params);
  return static_cast<bool>(out);
}

bool load_scene(const std::string& path, SceneParams* params) {
  std::ifstream in(path);
  if (!in) return false;
  std::ostringstream ss;
  ss << in.rdbuf();
  return scene_from_json(ss.str(), params);
}

}  // namespace printsdf
