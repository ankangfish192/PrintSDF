// Dependency-free unit tests. ctest runs this binary; exit code != 0 means failure.
#include <cmath>
#include <cstdio>
#include <vector>
#include <cstddef>
#include <memory>
#include <string>

#include "printsdf/json.h"
#include "printsdf/mesh.h"
#include "printsdf/mesh_io.h"
#include "printsdf/ops.h"
#include "printsdf/primitives.h"
#include "printsdf/scene.h"
#include "printsdf/stroke_builder.h"

using namespace printsdf;

namespace {
int failures = 0;
int checks = 0;

void check(bool condition, const char* what) {
  ++checks;
  if (!condition) { ++failures; std::printf("FAIL: %s\n", what); }
}

void nearly(float a, float b, float tol, const char* what) {
  ++checks;
  if (std::fabs(a - b) > tol) {
    ++failures;
    std::printf("FAIL: %s (got %f, want %f +/- %f)\n", what, a, b, tol);
  }
}
}  // namespace

int main() {
  // The shell's inner pole lies exactly on a grid vertex at this resolution.
  // Checking just edge incidence misses coincident vertices with distinct indices.
  {
    SceneParams p;
    p.preset = static_cast<int>(Preset::kThinShell) + 1;
    const Mesh shell = surface_nets(*build_scene(p), scene_bounds(p), 128);
    const ExportReport report = inspect_mesh(shell);
    check(report.degenerate == 0, "thin shell at 128 has no collapsed triangles");
    check(report.ok && analyse(shell).components == 1, "thin shell at 128 is one closed solid");
  }

  // ---- sphere
  const Sphere sphere(1.0f);
  nearly(sphere.eval(Vec3(0, 0, 0)), -1.0f, 1e-6f, "sphere centre = -r");
  nearly(sphere.eval(Vec3(1, 0, 0)), 0.0f, 1e-6f, "sphere on surface = 0");
  nearly(sphere.eval(Vec3(3, 0, 0)), 2.0f, 1e-6f, "sphere outside = r");
  nearly(sphere.lipschitz(), 1.0f, 1e-6f, "sphere K = 1");
  check(sphere.aabb().valid(), "sphere aabb valid");

  // ---- box
  const Box box(Vec3(0.5f, 0.5f, 0.5f));
  nearly(box.eval(Vec3(0, 0, 0)), -0.5f, 1e-6f, "box centre = -half");
  nearly(box.eval(Vec3(0.5f, 0, 0)), 0.0f, 1e-6f, "box on face = 0");
  nearly(box.eval(Vec3(0.8f, 0.8f, 0.8f)), std::sqrt(3.0f) * 0.3f, 1e-5f, "box corner");

  // ---- booleans
  const auto a = std::make_shared<Sphere>(1.0f);
  const auto b = std::make_shared<Sphere>(1.0f);
  const Union uni({a, b});
  const Intersection inter({a, b});
  nearly(uni.eval(Vec3(0, 0, 0)), -1.0f, 1e-6f, "union uses min");
  nearly(inter.eval(Vec3(0, 0, 0)), -1.0f, 1e-6f, "intersection uses max");
  {
    const auto ball = std::make_shared<Sphere>(1.0f);
    const auto cutter = std::make_shared<Plane>(Vec3(0.0f, 0.0f, -1.0f), 0.2f);
    const Subtraction half(ball, cutter);
    check(half.eval(Vec3(0.0f, 0.0f, -0.5f)) < 0.0f, "A - B keeps region outside B");
    check(half.eval(Vec3(0.0f, 0.0f, 0.8f)) > 0.0f, "A - B removes region inside B");
    const Subtraction flipped(cutter, ball);
    check(flipped.eval(Vec3(2.0f, 0.0f, 0.5f)) < 0.0f, "B - A keeps B outside A");
    check(half.eval(Vec3(2.0f, 0.0f, 0.5f)) > 0.0f, "A - B removes the same point");
  }

  // ---- smooth minimum
  nearly(smooth_min(0.4f, 0.1f, 0.01f) <= 0.1f + 1e-6f ? 1.0f : 0.0f, 1.0f, 0.0f, "smin <= min");
  nearly(smooth_min(0.4f, 0.1f, 0.0005f), 0.1f, 2e-3f, "smin(k->0) == min");
  {
    const SmoothUnion su(a, b, 0.2f);
    check(su.aabb().hi.x > a->aabb().hi.x, "smooth union aabb padded");
  }

  // ---- lipschitz bound honoured on samples
  {
    std::vector<NodePtr> kids{std::make_shared<Sphere>(0.7f), std::make_shared<Box>(Vec3(0.4f, 0.4f, 0.4f))};
    const Union u(kids);
    const float k = u.lipschitz();
    float worst = 0.0f;
    for (int i = 0; i < 200; ++i) {
      const float t = static_cast<float>(i) / 200.0f;
      const Vec3 p(-1.0f + 2.0f * t, 0.37f, -0.21f);
      const Vec3 q = p + Vec3(0.01f, -0.02f, 0.03f);
      worst = std::max(worst, std::fabs(u.eval(p) - u.eval(q)) / length(q - p));
    }
    check(worst <= k + 1e-3f, "field respects its Lipschitz bound");
  }

  // ---- gradients
  {
    const Vec3 p(0.8f, 0.3f, -0.2f);
    nearly(length(sphere.grad(p)), 1.0f, 1e-4f, "sphere |grad| = 1");
    const float h = 1e-3f;
    const Vec3 fd((sphere.eval(p + Vec3(h, 0, 0)) - sphere.eval(p - Vec3(h, 0, 0))) / (2 * h),
                  (sphere.eval(p + Vec3(0, h, 0)) - sphere.eval(p - Vec3(0, h, 0))) / (2 * h),
                  (sphere.eval(p + Vec3(0, 0, h)) - sphere.eval(p - Vec3(0, 0, h))) / (2 * h));
    nearly(length(sphere.grad(p) - fd), 0.0f, 1e-3f, "sphere gradient matches finite differences");
  }

  // ---- translation wrapper
  {
    const auto shifted = std::make_shared<Translate>(std::make_shared<Sphere>(0.5f), Vec3(1.0f, 0.0f, 0.0f));
    nearly(shifted->eval(Vec3(1.0f, 0.0f, 0.0f)), -0.5f, 1e-6f, "translated sphere centre");
    nearly(shifted->eval(Vec3(1.0f, 0.5f, 0.0f)), 0.0f, 1e-6f, "translated sphere surface");
    nearly(shifted->eval(Vec3(0.0f, 0.0f, 0.0f)), 0.5f, 1e-6f, "translated sphere old centre");
    nearly(shifted->lipschitz(), 1.0f, 1e-6f, "translation keeps K");
    check(shifted->aabb().lo.x > 0.4f, "translated aabb shifted");
  }

  // ---- six showcase presets: all buildable, watertight, single component
  {
    for (int i = 0; i < static_cast<int>(Preset::kCount); ++i) {
      SceneParams p;
      p.preset = i + 1;
      const auto s = build_scene(p);
      check(s != nullptr, "preset builds");
      const Mesh m = surface_nets(*s, scene_bounds(p), 96);
      const MeshStats ms = analyse(m);
      const bool hollow = (i == static_cast<int>(Preset::kThinShell));  // i is the 0-based preset index
      check(m.triangle_count() > 50, "preset has triangles");
      check(ms.closed, "preset mesh watertight");
      check(hollow ? (ms.components >= 1 && ms.components <= 2) : (ms.components == 1),
            "preset component count as expected");
      check(ms.volume > 0.0f, "preset outward orientation");
    }
  }

  // ---- capsule primitive
  {
    const Capsule capsule(Vec3(0, 0, 0), Vec3(1, 0, 0), 0.1f);
    nearly(capsule.eval(Vec3(0.5f, 0.0f, 0.0f)), -0.1f, 1e-5f, "capsule axial inside = -r");
    nearly(capsule.eval(Vec3(0.5f, 0.5f, 0.0f)), 0.4f, 1e-5f, "capsule radial distance");
    nearly(capsule.eval(Vec3(1.3f, 0.0f, 0.0f)), 0.2f, 1e-5f, "capsule cap distance");
    check(capsule.aabb().valid() && capsule.aabb().hi.x > 1.0f, "capsule aabb");
    nearly(length(capsule.grad(Vec3(0.5f, 0.5f, 0.0f))), 1.0f, 1e-4f, "capsule |grad| = 1");
  }

  // ---- continuous strokes: one drag = one object of capsule segments
  {
    SceneParams base;
    base.preset = 1;
    const float base_volume = analyse(surface_nets(*build_scene(base), scene_bounds(base), 64)).volume;

    SceneParams doc = base;
    Stroke line;
    line.kind = 0;
    line.radius = 0.12f;
    line.blend = 0.05f;
    for (int i = 0; i < 9; ++i) line.path.push_back(Vec3(0.30f + 0.05f * i, 0.42f, 0.0f));
    doc.strokes.push_back(line);
    check(doc.strokes.size() == 1, "one stroke object per drag");
    check(doc.segment_count() == 8, "nine points -> eight segments");

    const MeshStats ms = analyse(surface_nets(*build_scene(doc), scene_bounds(doc), 64));
    check(ms.closed, "stroke watertight");
    check(ms.components == 1, "stroke single component");
    check(ms.volume > base_volume + 0.005f, "stroke adds volume");

    SceneParams carved = base;
    Stroke cut = line;
    cut.kind = 1;
    carved.strokes.push_back(cut);
    check(analyse(surface_nets(*build_scene(carved), scene_bounds(carved), 64)).volume <
              base_volume - 0.005f,
          "carve stroke removes volume");

    SceneParams reloaded;
    check(scene_from_json(scene_to_json(doc), &reloaded), "path stroke json parses");
    check(reloaded.strokes.size() == 1 && reloaded.strokes[0].path.size() == 9,
          "path points round trip");
    const std::string legacy =
        "{\"version\":2,\"mode\":1,\"strokes\":[{\"kind\":0,\"center\":[0.1,0.2,0.3],\"radius\":0.1,\"blend\":0.05}]}";
    SceneParams old;
    check(scene_from_json(legacy, &old) && old.strokes.size() == 1 && old.strokes[0].path.size() == 1,
          "legacy centre strokes load");
    check(scene_from_json("{\"strokes\": []}", &old) == false, "rejects file without mode/preset");
  }

  // ---- StrokeBuilder: one drag -> one stroke, spacing thins dense input
  {
    StrokeBuildOptions opts;
    opts.radius = 0.12f;
    opts.blend = 0.05f;
    const Vec3 n(0, 0, 1);
    StrokeBuilder b;
    b.begin(Vec3(0, 0, 0.60f), n, opts);
    int accepted = 0;
    for (int i = 1; i <= 20; ++i) {
      if (b.add(Vec3(0.02f * i, 0, 0.60f), n)) ++accepted;
    }
    check(accepted > 0, "builder accepts some samples");
    check(accepted < 20, "builder thins dense samples by spacing");
    check(b.rejected() == static_cast<std::size_t>(20 - accepted), "builder counts rejections");
    const Stroke s = b.finish();
    check(s.path.size() == static_cast<std::size_t>(accepted) + 1, "path = accepted + first point");
    check(!b.active(), "builder inactive after finish");

    // a sparse drag keeps every point
    StrokeBuilder b2;
    b2.begin(Vec3(0, 0, 0.6f), n, opts);
    int accepted2 = 0;
    for (int i = 1; i <= 8; ++i) {
      if (b2.add(Vec3(0.15f * i, 0, 0.6f), n)) ++accepted2;
    }
    check(accepted2 == 8, "sparse drag keeps every point");
  }

  // ---- brush primitives: cylinder, round cone, frame
  {
    const Cylinder cyl(0.30f, 0.20f);
    nearly(cyl.eval(Vec3(0.50f, 0.0f, 0.0f)), 0.20f, 1e-4f, "cylinder radial distance");
    nearly(cyl.eval(Vec3(0.0f, 0.0f, 0.0f)), -0.20f, 1e-4f, "cylinder inside");
    nearly(cyl.eval(Vec3(0.0f, 0.40f, 0.0f)), 0.20f, 1e-4f, "cylinder cap distance");

    const RoundCone rc(Vec3(0, 0, 0), Vec3(1, 0, 0), 0.10f, 0.10f);
    nearly(rc.eval(Vec3(0.5f, 0.5f, 0.0f)), 0.40f, 1e-3f, "round cone with equal radii = capsule");
    const RoundCone spike(Vec3(0, 0, 0), Vec3(1, 0, 0), 0.20f, 0.02f);
    check(spike.eval(Vec3(0.0f, 0.30f, 0.0f)) > 0.05f, "tapered cone is thinner near the tip");

    const Vec3 ex(0.7071068f, 0.7071068f, 0.0f);
    const Vec3 ey(-0.7071068f, 0.7071068f, 0.0f);
    auto box = std::make_shared<Box>(Vec3(0.25f, 0.25f, 0.25f));
    const Frame frame(box, Vec3(0.0f, 0.0f, 0.0f), ex, ey, Vec3(0.0f, 0.0f, 1.0f));
    nearly(frame.eval(ex * 0.25f + ey * 0.25f), 0.0f, 1e-4f, "frame maps corners exactly");
    nearly(frame.eval(ex * 0.80f), 0.55f, 1e-3f, "frame external distance");
    nearly(length(frame.grad(ex * 0.80f)), 1.0f, 5e-2f, "frame gradient stays unit");
    const Aabb fb = frame.aabb();
    check(fb.valid() && fb.hi.x > 0.3f, "frame aabb is the rotated box");

    auto sphere = std::make_shared<Sphere>(0.50f);
    auto brush = std::make_shared<Capsule>(Vec3(-0.2f, 0.55f, 0.0f), Vec3(0.2f, 0.55f, 0.0f), 0.12f);
    const Inflate clay(sphere, brush, 0.10f, 0.20f);
    check(sphere->eval(Vec3(0.0f, 0.53f, 0.0f)) > 0.0f, "base sphere is outside at y=0.53");
    check(clay.eval(Vec3(0.0f, 0.53f, 0.0f)) < 0.0f, "clay moves the surface outward");
    nearly(clay.eval(Vec3(0.0f, -0.50f, 0.0f)), sphere->eval(Vec3(0.0f, -0.50f, 0.0f)), 1e-3f,
           "clay leaves the far side untouched");
    check(clay.lipschitz() > 1.0f, "clay raises the lipschitz bound");
  }

  // ---- five brush shapes are distinguishable, and clay differs from boolean
  {
    auto arc = [](int shape, int style) {
      Stroke s;
      s.kind = 0;
      s.shape = shape;
      s.style = style;
      s.radius = 0.14f;
      s.blend = 0.05f;
      for (int i = 0; i < 10; ++i) {
        const float t = -0.10f + 1.15f * static_cast<float>(i) / 9.0f;
        const Vec3 n = normalize(Vec3(std::cos(t), std::sin(t), 0.25f));
        s.path.push_back(n * (0.60f - 0.30f * s.radius));
        s.normals.push_back(n);
      }
      return s;
    };

    float volumes[5] = {0, 0, 0, 0, 0};
    bool all_closed = true;
    for (int shape = 0; shape < 5; ++shape) {
      SceneParams p;
      p.preset = 1;
      p.strokes.push_back(arc(shape, 0));
      const Mesh mesh = surface_nets(*build_scene(p), scene_bounds(p), 72);
      const MeshStats st = analyse(mesh);
      volumes[shape] = st.volume;
      all_closed = all_closed && st.closed && st.components == 1;
    }
    check(all_closed, "five brush shapes stay watertight");
    check(std::fabs(volumes[0] - volumes[1]) > 1e-4f, "ball vs box stroke differ");
    check(std::fabs(volumes[0] - volumes[2]) > 1e-4f, "ball vs plate stroke differ");
    check(std::fabs(volumes[0] - volumes[3]) > 1e-4f, "ball vs rod stroke differ");
    check(std::fabs(volumes[0] - volumes[4]) > 1e-4f, "ball vs cone stroke differ");

    SceneParams sb;
    sb.preset = 1;
    sb.strokes.push_back(arc(0, 0));
    SceneParams sc;
    sc.preset = 1;
    sc.strokes.push_back(arc(0, 1));
    const MeshStats mb = analyse(surface_nets(*build_scene(sb), scene_bounds(sb), 72));
    const MeshStats mc = analyse(surface_nets(*build_scene(sc), scene_bounds(sc), 72));
    check(mc.closed && mc.components == 1, "clay stroke watertight");
    check(mc.volume > mb.volume, "clay adds more volume than boolean");
    check(sc.clay_count() == 1 && sb.clay_count() == 0, "clay counter");

    SceneParams reloaded;
    check(scene_from_json(scene_to_json(sc), &reloaded), "shape/style json parses");
    check(reloaded.strokes[0].shape == 0 && reloaded.strokes[0].style == 1, "shape and style round trip");
    check(reloaded.strokes[0].normals.size() == sc.strokes[0].normals.size(), "normals round trip");
    const std::string v3 =
        "{\"version\":3,\"mode\":1,\"strokes\":[{\"kind\":0,\"radius\":0.1,\"blend\":0.05,\"path\":[[0,0,0],[0.1,0,0]]}]}";
    SceneParams old;
    check(scene_from_json(v3, &old) && old.strokes.size() == 1 && old.strokes[0].shape == 0,
          "v3 strokes get default shape/style");
  }

  // ---- view-space brush, clay profiles, X symmetry
  {
    // slab is an exact distance to an infinite slab
    const Slab slab(Vec3(0, 0, 1), -0.2f, 0.2f);
    nearly(slab.eval(Vec3(0, 0, 0.5f)), 0.3f, 1e-5f, "slab outside");
    nearly(slab.eval(Vec3(0, 0, 0.1f)), -0.1f, 1e-5f, "slab inside");
    check(slab.eval(Vec3(9.0f, 9.0f, 0.0f)) < 0.0f, "slab infinite in plane");
    nearly(length(slab.grad(Vec3(0, 0, 0.5f))), 1.0f, 1e-5f, "slab unit gradient");

    // profiles: all C1, but different shapes -> different pile heights
    auto sphere = std::make_shared<Sphere>(0.50f);
    auto brush = std::make_shared<Capsule>(Vec3(-0.2f, 0.5f, 0.0f), Vec3(0.2f, 0.5f, 0.0f), 0.12f);
    float heights[4] = {0, 0, 0, 0};
    for (int profile = 0; profile < 4; ++profile) {
      const Inflate clay(sphere, brush, 0.10f, 0.20f, profile);
      check(clay.lipschitz() > 1.0f, "profile inflate raises the lipschitz bound");
      float t = 0.0f;
      while (t < 0.2f && clay.eval(Vec3(0.0f, 0.50f + t, 0.0f)) < 0.0f) t += 1e-3f;
      heights[profile] = t;
    }
    check(heights[1] > heights[0], "dome pile taller than clay pile");
    check(heights[2] > heights[1], "plateau pile taller than dome pile");
    check(heights[3] < heights[2], "spike pile lower than plateau pile");

    // mirror_x flips x and keeps the rest
    Stroke s;
    s.kind = 0;
    s.shape = static_cast<int>(BrushShape::kBall);
    s.radius = 0.12f;
    for (int k = 0; k < 5; ++k) {
      s.path.push_back(Vec3(0.35f + 0.02f * k, -0.1f + 0.05f * k, 0.4f));
      s.normals.push_back(Vec3(0.6f, 0.0f, 0.8f));
    }
    const Stroke m = mirror_x(s);
    check(std::fabs(m.path[2].x + s.path[2].x) < 1e-6f, "mirror flips x");
    check(std::fabs(m.path[2].y - s.path[2].y) < 1e-6f, "mirror keeps y");
    check(std::fabs(m.normals[2].x + s.normals[2].x) < 1e-6f, "mirror flips the normal x");

    // view-space pill decal vs surface-space sweep: both watertight, different volume
    auto make_pill = [](int space) {
      Stroke p;
      p.kind = 0;
      p.shape = static_cast<int>(BrushShape::kPill);
      p.space = space;
      p.radius = 0.12f;
      p.blend = 0.04f;
      p.view_w = Vec3(0, 0, 1);
      p.view_u = Vec3(1, 0, 0);
      p.view_v = Vec3(0, 1, 0);
      for (int k = 0; k <= 8; ++k) {
        const float t = -0.30f + 0.60f * static_cast<float>(k) / 8.0f;
        p.path.push_back(Vec3(t, 0.30f, 0.40f));
        p.normals.push_back(Vec3(0, 0, 1));
      }
      return p;
    };
    SceneParams pv;
    pv.preset = 2;
    pv.strokes.push_back(make_pill(1));
    const MeshStats vms = analyse(surface_nets(*build_scene(pv), scene_bounds(pv), 80));
    check(vms.closed, "view-space pill watertight");
    check(vms.components == 1, "view-space pill one component");
    SceneParams ps;
    ps.preset = 2;
    ps.strokes.push_back(make_pill(0));
    const MeshStats sms = analyse(surface_nets(*build_scene(ps), scene_bounds(ps), 80));
    check(std::fabs(vms.volume - sms.volume) > 1e-4f, "view-space differs from surface-space sweep");

    // five clay styles are all watertight and pairwise distinct
    float volumes[5] = {0, 0, 0, 0, 0};
    bool closed_all = true;
    for (int style = 0; style < 5; ++style) {
      SceneParams p;
      p.preset = 2;
      Stroke st;
      st.kind = 0;
      st.shape = static_cast<int>(BrushShape::kBall);
      st.style = style;
      st.radius = 0.12f;
      st.blend = 0.05f;
      for (int k = 0; k <= 8; ++k) {
        const float t = -0.28f + 0.56f * static_cast<float>(k) / 8.0f;
        st.path.push_back(Vec3(t, 0.0f, 0.40f - 0.30f * st.radius));
        st.normals.push_back(Vec3(0, 0, 1));
      }
      p.strokes.push_back(st);
      const MeshStats ms = analyse(surface_nets(*build_scene(p), scene_bounds(p), 96));
      volumes[style] = ms.volume;
      closed_all = closed_all && ms.closed;
    }
    check(closed_all, "five clay styles watertight");
    bool distinct = true;
    for (int i = 0; i < 5; ++i) {
      for (int j = i + 1; j < 5; ++j) {
        if (std::fabs(volumes[i] - volumes[j]) < 1e-4f) distinct = false;
      }
    }
    check(distinct, "five clay styles are pairwise distinct");

    // JSON keeps space / view basis / symmetry
    SceneParams doc;
    doc.preset = 2;
    doc.symmetry = 1;
    Stroke vp = make_pill(1);
    doc.strokes.push_back(vp);
    doc.strokes.push_back(mirror_x(vp));
    SceneParams reloaded;
    check(scene_from_json(scene_to_json(doc), &reloaded), "symmetry+space json parses");
    check(reloaded.symmetry == 1, "symmetry round trips");
    check(reloaded.strokes.size() == 2, "mirrored strokes round trip");
    check(reloaded.strokes[0].space == 1, "brush space round trips");
    nearly(reloaded.strokes[0].view_w.z, 1.0f, 1e-5f, "view axis round trips");
  }

  // ---- json
  {
    const auto scene = std::make_shared<SmoothUnion>(
        std::make_shared<Sphere>(0.5f), std::make_shared<Box>(Vec3(0.3f, 0.2f, 0.1f)), 0.1f);
    const std::string json = to_json(*scene);
    check(json.find("\"version\":1") != std::string::npos, "json has version");
    check(json.find("\"type\":\"smooth_union\"") != std::string::npos, "json has operator type");
  }

  // ---- scene round trip
  {
    SceneParams p;
    p.mode = 2;
    p.sphere_radius = 0.42f;
    p.box_half = 0.66f;
    p.blend_k = 0.17f;
    SceneParams q;
    check(scene_from_json(scene_to_json(p), &q), "scene json parses");
    check(q.mode == p.mode, "scene mode round trips");
    nearly(q.sphere_radius, p.sphere_radius, 1e-4f, "scene radius round trips");
    nearly(q.blend_k, p.blend_k, 1e-4f, "scene blend round trips");
    check(scene_from_json("{}", &q) == false, "rejects foreign json");
  }

  // ---- mesh export is watertight and outward oriented
  {
    SceneParams p;
    const auto scene = build_scene(p);
    const Mesh mesh = surface_nets(*scene, scene_bounds(p), 48);
    const MeshStats ms = analyse(mesh);
    check(mesh.triangle_count() > 100, "surface nets produces triangles");
    check(ms.closed, "surface nets mesh is watertight");
    check(ms.volume > 0.0f, "surface nets normals point outwards");
    check(ms.components == 1, "surface nets yields one component");
  }

  std::printf("%d checks, %d failures\n", checks, failures);
  if (failures == 0) std::printf("ALL TESTS PASSED\n");
  return failures == 0 ? 0 : 1;
}
