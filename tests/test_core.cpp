// Dependency-free unit tests. ctest runs this binary; exit code != 0 means failure.
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>
#include <cstddef>
#include <memory>
#include <string>

#include "printsdf/json.h"
#include "printsdf/mesh.h"
#include "printsdf/mesh_io.h"
#include "printsdf/ops.h"
#include "printsdf/primitives.h"
#include "printsdf/analysis.h"
#include "printsdf/dataset.h"
#include "printsdf/feature_histogram.h"
#include "printsdf/heatmap.h"
#include "printsdf/opening.h"
#include "printsdf/report.h"
#include "printsdf/scene.h"
#include "printsdf/stroke_builder.h"
#include "render/cpu_renderer.h"

using namespace printsdf;

namespace {
int failures = 0;
int checks = 0;

struct CountingNode : public SdfNode {
  mutable int evals = 0;
  float radius = 0.5f;
  float eval(const Vec3& p) const override {
    ++evals;
    return length(p) - radius;
  }
  Vec3 grad(const Vec3& p) const override { return normalize(p); }
  float lipschitz() const override { return 1.0f; }
  Aabb aabb() const override {
    return Aabb(Vec3(-radius, -radius, -radius), Vec3(radius, radius, radius));
  }
  void write_json(std::ostream&) const override {}
};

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
    vp.view_u = Vec3(0.8f, 0.6f, 0);
    vp.view_v = Vec3(-0.6f, 0.8f, 0);
    vp.path.front().x = std::nextafter(0.25f, 1.0f);
    doc.strokes.push_back(vp);
    doc.strokes.push_back(mirror_x(vp));
    SceneParams reloaded;
    check(scene_from_json(scene_to_json(doc), &reloaded), "symmetry+space json parses");
    check(reloaded.symmetry == 1, "symmetry round trips");
    check(reloaded.strokes.size() == 2, "mirrored strokes round trip");
    if (reloaded.strokes.size() != 2) return 1;
    check(reloaded.strokes[0].space == 1, "brush space round trips");
    check(reloaded.strokes[0].view_v.x == vp.view_v.x &&
          reloaded.strokes[1].view_v.x == -vp.view_v.x, "mirrored view axis survives reload");
    check(!reloaded.strokes[0].path.empty() && reloaded.strokes[0].path.front().x == vp.path.front().x,
          "stroke coordinates round trip without losing float precision");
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

  // ---- attribute sampling: distance + material + source
  {
    const Sphere sphere(0.5f);
    const Vec3 outside(0.8f, 0.1f, -0.2f);
    const SdfSample plain = sphere.sample(outside);
    nearly(plain.distance, sphere.eval(outside), 1e-6f, "sample distance matches eval");
    check(plain.material == -1 && plain.source == -1, "untagged leaf has no owner");

    const auto left = std::make_shared<AttributeTag>(
        std::make_shared<Translate>(std::make_shared<Sphere>(0.5f), Vec3(-0.5f, 0.0f, 0.0f)), 1, 11);
    const auto right = std::make_shared<AttributeTag>(
        std::make_shared<Translate>(std::make_shared<Sphere>(0.5f), Vec3(0.5f, 0.0f, 0.0f)), 2, 22);
    const Union uni(std::vector<NodePtr>{left, right});

    const Vec3 near_left(-0.7f, 0.0f, 0.0f);
    const SdfSample sl = uni.sample(near_left);
    nearly(sl.distance, uni.eval(near_left), 1e-6f, "union sample distance matches eval");
    check(sl.material == 1 && sl.source == 11, "union picks the nearer tag");

    const Vec3 near_right(0.7f, 0.0f, 0.0f);
    const SdfSample sr = uni.sample(near_right);
    check(sr.material == 2 && sr.source == 22, "union picks the other tag");

    const auto tie_a = std::make_shared<AttributeTag>(std::make_shared<Sphere>(0.5f), 3, 33);
    const auto tie_b = std::make_shared<AttributeTag>(std::make_shared<Sphere>(0.5f), 4, 44);
    const Union tie(std::vector<NodePtr>{tie_a, tie_b});
    const SdfSample st = tie.sample(Vec3(0.8f, 0.0f, 0.0f));
    check(st.material == -1 && st.source == -1, "exact union tie clears ownership");

    // A tag is transparent to the field and its other queries.
    const auto tagged_plain =
        std::make_shared<AttributeTag>(std::make_shared<Sphere>(0.5f), 1, 11);
    nearly(tagged_plain->eval(outside), sphere.eval(outside), 1e-6f, "tag keeps eval");
    nearly(tagged_plain->eval(Vec3(0.8f, 0.0f, 0.0f)), 0.3f, 1e-6f,
           "tag preserves the analytic distance");
    nearly(tagged_plain->lipschitz(), 1.0f, 1e-6f, "tag keeps lipschitz");
    check(tagged_plain->aabb().valid(), "tag keeps aabb");
    check(tagged_plain->aabb().contains(Vec3(0.5f, 0.0f, 0.0f)), "tag aabb contains the surface");
    nearly(length(tagged_plain->grad(outside)), 1.0f, 1e-4f, "tag keeps grad");
    {
      const Vec3 fp(0.8f, 0.3f, -0.2f);
      const float h = 1e-3f;
      const Vec3 fd(
          (tagged_plain->eval(fp + Vec3(h, 0, 0)) - tagged_plain->eval(fp - Vec3(h, 0, 0))) / (2 * h),
          (tagged_plain->eval(fp + Vec3(0, h, 0)) - tagged_plain->eval(fp - Vec3(0, h, 0))) / (2 * h),
          (tagged_plain->eval(fp + Vec3(0, 0, h)) - tagged_plain->eval(fp - Vec3(0, 0, h))) /
              (2 * h));
      nearly(length(tagged_plain->grad(fp) - fd), 0.0f, 1e-3f,
             "tag gradient matches finite differences");
      const Vec3 lp(-1.0f, 0.37f, -0.21f);
      const Vec3 lq = lp + Vec3(0.01f, -0.02f, 0.03f);
      check(std::fabs(tagged_plain->eval(lp) - tagged_plain->eval(lq)) <=
                tagged_plain->lipschitz() * length(lq - lp) + 1e-4f,
            "tag respects the lipschitz bound");
    }

    // Intersection picks the max-distance child (the tighter constraint).
    const auto big = std::make_shared<AttributeTag>(std::make_shared<Sphere>(1.0f), 5, 55);
    const auto small = std::make_shared<AttributeTag>(std::make_shared<Sphere>(0.5f), 6, 66);
    const Intersection inter(std::vector<NodePtr>{big, small});
    const SdfSample si = inter.sample(Vec3(0.0f, 0.0f, 0.0f));
    nearly(si.distance, inter.eval(Vec3(0.0f, 0.0f, 0.0f)), 1e-6f,
           "intersection sample distance matches eval");
    check(si.material == 6 && si.source == 66, "intersection picks the max distance");

    // Subtraction: a cut face belongs to the cutter; an untagged cutter falls back to A.
    const auto solid = std::make_shared<AttributeTag>(std::make_shared<Sphere>(1.0f), 7, 77);
    const auto cutter = std::make_shared<AttributeTag>(
        std::make_shared<Translate>(std::make_shared<Sphere>(1.0f), Vec3(1.0f, 0.0f, 0.0f)), 8, 88);
    const Subtraction cut(solid, cutter);
    const Vec3 seam(0.0f, 0.0f, 0.0f);
    const SdfSample sc = cut.sample(seam);
    nearly(sc.distance, cut.eval(seam), 1e-6f, "subtraction sample distance matches eval");
    check(sc.material == 8 && sc.source == 88, "subtraction cut face belongs to the cutter");
    const Subtraction cut_fallback(
        solid, std::make_shared<Translate>(std::make_shared<Sphere>(1.0f), Vec3(1.0f, 0.0f, 0.0f)));
    check(cut_fallback.sample(seam).material == 7, "untagged cutter falls back to the solid tag");

    // Smooth union keeps the nearer side's tag and the smin distance.
    const auto sa = std::make_shared<AttributeTag>(std::make_shared<Sphere>(0.5f), 9, 99);
    const auto sb = std::make_shared<AttributeTag>(
        std::make_shared<Translate>(std::make_shared<Sphere>(0.5f), Vec3(0.8f, 0.0f, 0.0f)), 10, 100);
    const SmoothUnion su(sa, sb, 0.1f);
    const Vec3 su_pa(-0.8f, 0.0f, 0.0f);
    const SdfSample sua = su.sample(su_pa);
    nearly(sua.distance, su.eval(su_pa), 1e-6f, "smooth union sample distance matches eval");
    check(sua.material == 9 && sua.source == 99, "smooth union keeps the nearer tag");
    check(su.sample(Vec3(1.2f, 0.0f, 0.0f)).material == 10, "smooth union keeps the other tag");

    // Wrappers pass the tag through; inflate keeps the base tag (the brush is a tool).
    const auto translated = std::make_shared<Translate>(sa, Vec3(0.2f, 0.0f, 0.0f));
    const SdfSample strans = translated->sample(Vec3(-0.6f, 0.0f, 0.0f));
    check(strans.material == 9 && strans.source == 99, "translate keeps the tag");
    const Round rounded(sa, 0.1f);
    const Vec3 rp(-0.8f, 0.0f, 0.0f);
    const SdfSample sround = rounded.sample(rp);
    nearly(sround.distance, rounded.eval(rp), 1e-6f, "round sample distance matches eval");
    check(sround.material == 9, "round keeps the tag");

    const auto box =
        std::make_shared<AttributeTag>(std::make_shared<Box>(Vec3(0.25f, 0.25f, 0.25f)), 11, 111);
    const Vec3 ex(0.7071068f, 0.7071068f, 0.0f);
    const Vec3 ey(-0.7071068f, 0.7071068f, 0.0f);
    const Frame frame(box, Vec3(0.0f, 0.0f, 0.0f), ex, ey, Vec3(0.0f, 0.0f, 1.0f));
    check(frame.sample(ex * 0.6f).material == 11, "frame keeps the tag");

    const auto clay_brush =
        std::make_shared<Capsule>(Vec3(-0.2f, 0.55f, 0.0f), Vec3(0.2f, 0.55f, 0.0f), 0.12f);
    const Inflate clay(sa, clay_brush, 0.10f, 0.20f);
    const Vec3 cp(0.0f, 0.53f, 0.0f);
    const SdfSample sclay = clay.sample(cp);
    nearly(sclay.distance, clay.eval(cp), 1e-6f, "inflate sample distance matches eval");
    check(sclay.material == 9, "inflate keeps the base tag");

    // Sampling must not double the evaluation count: one sample per child.
    const auto c1 = std::make_shared<CountingNode>();
    const auto c2 = std::make_shared<CountingNode>();
    const Union counted(std::vector<NodePtr>{c1, c2});
    c1->evals = 0;
    c2->evals = 0;
    (void)counted.sample(Vec3(0.0f, 0.0f, 0.0f));
    check(c1->evals == 1 && c2->evals == 1, "sample evaluates each child once");

    // Raycast records the hit material/source.
    const auto tagged_sphere =
        std::make_shared<AttributeTag>(std::make_shared<Sphere>(0.5f), 12, 120);
    float t_hit = 0.0f;
    Vec3 hit_normal;
    int hit_material = -1, hit_source = -1;
    check(raycast(*tagged_sphere, Vec3(0.0f, 0.0f, 2.0f), Vec3(0.0f, 0.0f, -1.0f), 10.0f,
                  &t_hit, &hit_normal, &hit_material, &hit_source),
          "raycast hits a tagged sphere");
    check(hit_material == 12 && hit_source == 120, "raycast records the hit material");

    // Scene tagging: base = 0, first boolean stroke = 1.
    SceneParams tagged;
    tagged.preset = 1;  // sphere radius 0.60
    Stroke stroke;
    stroke.kind = 0;
    stroke.radius = 0.12f;
    stroke.blend = 0.05f;
    stroke.path = {Vec3(0.6f, 0.0f, 0.0f), Vec3(1.0f, 0.0f, 0.0f)};
    tagged.strokes.push_back(stroke);
    const auto scene = build_scene(tagged);
    const SdfSample base_sample = scene->sample(Vec3(0.0f, -0.6f, 0.0f));
    check(base_sample.material == 0 && base_sample.source == 0, "scene tags the base as 0");
    const SdfSample stroke_sample = scene->sample(Vec3(1.0f, 0.2f, 0.0f));
    check(stroke_sample.material == 1 && stroke_sample.source == 1, "scene tags the first stroke as 1");

    // The tagged tree must agree with eval everywhere.
    float worst = 0.0f;
    for (int preset = 1; preset <= static_cast<int>(Preset::kCount); ++preset) {
      SceneParams p;
      p.preset = preset;
      const auto s = build_scene(p);
      for (int i = 0; i < 12; ++i) {
        const Vec3 q(-0.9f + 1.8f * static_cast<float>(i) / 11.0f, 0.37f, -0.21f);
        worst = std::max(worst, std::fabs(s->sample(q).distance - s->eval(q)));
      }
    }
    check(worst < 1e-5f, "tagged presets keep sample distance equal to eval");
  }

  // ---- surface attributes: thickness, overhang, ownership
  {
    AnalysisOptions opt;
    opt.thickness_directions = 5;
    opt.tilt_deg = 30.0f;

    // Sphere shell: outer R=0.60, inner R=0.55, wall t=0.05.
    const Subtraction shell(std::make_shared<Sphere>(0.60f), std::make_shared<Sphere>(0.55f));
    const SurfaceAttributes sh = analyse_surface(shell, Vec3(0.60f, 0.0f, 0.0f), opt);
    nearly(sh.distance, 0.0f, 1e-3f, "shell residual is near zero");
    nearly(sh.position.x, 0.60f, 1e-3f, "shell point is refined to the surface");
    nearly(sh.normal.x, 1.0f, 1e-3f, "shell normal points outwards");
    nearly(sh.thickness.normal_exit, 0.05f, 0.0025f, "shell normal thickness");
    nearly(sh.thickness.medial_2f, 0.05f, 0.0025f, "shell medial thickness");
    check(sh.thickness.normal_resolved, "shell normal direction resolves");
    check(sh.thickness.status == ProbeStatus::kOk, "shell status is ok");
    check(sh.thickness.coverage > 0.99f, "shell coverage is complete");
    check(sh.thickness.min_exit <= sh.thickness.normal_exit + 1e-4f,
          "shell min exit is not longer than the normal chord");

    // Plate: 0.10 thick along Y.
    const Box plate(Vec3(0.40f, 0.05f, 0.40f));
    const SurfaceAttributes pl = analyse_surface(plate, Vec3(0.0f, 0.05f, 0.0f), opt);
    nearly(pl.thickness.normal_exit, 0.10f, 0.003f, "plate normal thickness");
    nearly(pl.thickness.medial_2f, 0.10f, 0.003f, "plate medial thickness");
    check(pl.thickness.status == ProbeStatus::kOk, "plate status is ok");

    // Rod: radius 0.02 -> the normal chord is the diameter 0.04.
    const Cylinder rod(0.02f, 0.30f);
    const SurfaceAttributes rd = analyse_surface(rod, Vec3(0.02f, 0.0f, 0.0f), opt);
    nearly(rd.thickness.normal_exit, 0.04f, 0.002f, "rod normal thickness");
    nearly(rd.thickness.medial_2f, 0.04f, 0.002f, "rod medial thickness");
    check(rd.thickness.min_exit <= rd.thickness.normal_exit + 1e-4f,
          "tilted rays do not exceed the normal chord");

    // Overhang: top 0 deg, equator 90 deg, bottom 180 deg.
    const Sphere unit(1.0f);
    const SurfaceAttributes top = analyse_surface(unit, Vec3(0.0f, 1.0f, 0.0f), opt);
    nearly(top.overhang_deg, 0.0f, 1e-3f, "sphere top overhang angle");
    check(!top.overhang_candidate, "sphere top is not a support candidate");
    const SurfaceAttributes side = analyse_surface(unit, Vec3(1.0f, 0.0f, 0.0f), opt);
    nearly(side.overhang_deg, 90.0f, 1e-3f, "sphere equator overhang angle");
    check(!side.overhang_candidate, "vertical wall is not a support candidate");
    const SurfaceAttributes bottom = analyse_surface(unit, Vec3(0.0f, -1.0f, 0.0f), opt);
    nearly(bottom.overhang_deg, 180.0f, 1e-3f, "sphere bottom overhang angle");
    check(bottom.overhang_candidate, "sphere bottom is a support candidate");

    // A solid sphere's normal chord is the diameter; the medial estimate agrees.
    nearly(bottom.thickness.normal_exit, 2.0f, 0.01f, "solid sphere normal chord");
    nearly(bottom.thickness.medial_2f, 2.0f, 0.01f, "solid sphere medial thickness");

    // An open half-space has no exit: this must be an explicit unknown, not a zero.
    const Plane half_space(Vec3(0.0f, 1.0f, 0.0f), 0.0f);
    const SurfaceAttributes hs = analyse_surface(half_space, Vec3(0.0f, 0.0f, 0.0f), opt);
    check(!hs.thickness.normal_resolved, "half-space normal direction does not resolve");
    check(hs.thickness.status == ProbeStatus::kNoExit, "half-space status is no-exit");

    // Ownership is carried into the surface record.
    const auto tagged = std::make_shared<AttributeTag>(std::make_shared<Sphere>(0.5f), 4, 44);
    const SurfaceAttributes ta = analyse_surface(*tagged, Vec3(0.5f, 0.0f, 0.0f), opt);
    check(ta.material == 4 && ta.source == 44, "surface record keeps material/source");
    check(std::string(probe_status_name(ProbeStatus::kOk)) == "ok", "status name helper");
  }

  // ---- heatmap bundle: attributes -> coloured mesh + preview + CSV
  {
    HeatmapOptions ho;
    ho.metric = HeatmapMetric::kThicknessNormal;
    ho.analysis.thickness_directions = 1;
    ho.analysis.max_thickness = 2.0f;
    const Sphere sphere(0.5f);
    const Mesh mesh = surface_nets(
        sphere, Aabb(Vec3(-0.6f, -0.6f, -0.6f), Vec3(0.6f, 0.6f, 0.6f)), 24);
    const auto vertices = evaluate_mesh_heatmap(sphere, mesh, ho);
    check(vertices.size() == mesh.positions.size(), "heatmap covers every vertex");
    const HeatmapSummary summary = summarise_heatmap(mesh, vertices, ho);
    check(summary.known > 0 && summary.unknown == 0, "sphere heatmap is fully known");
    check(summary.median_value > 0.9f && summary.median_value < 1.1f,
          "sphere normal thickness is the diameter");

    const std::string prefix = "printsdf_test_heatmap";
    check(write_heatmap_bundle(prefix, mesh, vertices, summary, ho), "heatmap bundle writes");
    std::ifstream ply(prefix + ".ply");
    std::string magic;
    ply >> magic;
    check(magic == "ply", "PLY header");
    std::ifstream bmp(prefix + ".bmp", std::ios::binary);
    char bm[2] = {0, 0};
    bmp.read(bm, 2);
    check(bm[0] == 'B' && bm[1] == 'M', "BMP header");
    std::ifstream obj(prefix + ".obj");
    std::string line;
    bool has_usemtl = false;
    while (std::getline(obj, line)) {
      if (line.rfind("usemtl", 0) == 0) {
        has_usemtl = true;
        break;
      }
    }
    check(has_usemtl, "OBJ has material groups");
    for (const char* ext : {".ply", ".obj", ".mtl", ".bmp", ".csv", "_summary.txt", ".html"}) {
      std::remove((prefix + ext).c_str());
    }
  }

  // ---- mesh report: export-ready precheck (topology + area + bounds + verdict)
  {
    // Watertight sphere: closed, no holes, volume and area match the analytic values.
    const Sphere sphere(0.5f);
    const Mesh mesh = surface_nets(
        sphere, Aabb(Vec3(-0.6f, -0.6f, -0.6f), Vec3(0.6f, 0.6f, 0.6f)), 48);
    const MeshReport r = make_mesh_report(mesh);
    check(r.vertices > 0 && r.triangles > 0, "report counts the mesh");
    check(r.closed, "sphere mesh is closed");
    check(r.watertight, "sphere mesh is watertight");
    check(r.exportable(), "sphere mesh is export-ready");
    check(r.boundary_edges == 0, "sphere has no boundary edges");
    check(r.boundary_loops == 0, "sphere has no hole loops");
    check(r.nonmanifold_edges == 0, "sphere has no non-manifold edges");
    check(r.components == 1, "sphere is one component");
    check(r.orientation_ok, "sphere orientation is outward");
    nearly(r.volume, 4.0f / 3.0f * 3.14159265f * 0.125f, 0.01f, "sphere volume ~ 4/3 pi r^3");
    nearly(r.surface_area, 4.0f * 3.14159265f * 0.25f, 0.02f, "sphere area ~ 4 pi r^2");
    check(r.bounds.lo.x < -0.45f && r.bounds.hi.x > 0.45f, "report bounds enclose the sphere");
    check(r.issues.empty(), "exportable mesh has no issues");

    // An open quad: two triangles, one boundary ring, not exportable.
    Mesh open;
    open.positions = {Vec3(0, 0, 0), Vec3(1, 0, 0), Vec3(1, 1, 0), Vec3(0, 1, 0)};
    open.triangles = {{0, 1, 2}, {0, 2, 3}};
    const MeshReport ro = make_mesh_report(open);
    check(!ro.closed, "open quad is not closed");
    check(!ro.exportable(), "open quad is not export-ready");
    check(ro.boundary_edges == 4, "open quad has four boundary edges");
    check(ro.boundary_loops == 1, "open quad forms one hole loop");
    check(ro.components == 1, "open quad is one component");
    check(!ro.issues.empty(), "open quad reports issues");
    check(ro.surface_area > 0.9f && ro.surface_area < 1.1f, "open quad area is 1");

    // Empty mesh: 0 boundary edges and volume 0 must not pass the export gate vacuously.
    const MeshReport re = make_mesh_report(Mesh{});
    check(!re.exportable(), "empty mesh is not export-ready");
    check(!re.closed, "empty mesh is not closed");

    // Writing the report produces both files and key fields survive round trip.
    const std::string prefix = "printsdf_test_report";
    check(write_mesh_report(prefix, r), "report writes files");
    std::ifstream txt(prefix + "_report.txt");
    std::string body((std::istreambuf_iterator<char>(txt)), std::istreambuf_iterator<char>());
    check(body.find("export-ready") != std::string::npos, "txt mentions export-ready");
    check(body.find("yes") != std::string::npos, "txt says export-ready yes");
    std::ifstream j(prefix + "_report.json");
    std::string jbody((std::istreambuf_iterator<char>(j)), std::istreambuf_iterator<char>());
    check(jbody.find("\"closed\": true") != std::string::npos, "json has closed true");
    check(jbody.find("\"issues\": []") != std::string::npos, "json has empty issues");
    std::remove((prefix + "_report.txt").c_str());
    std::remove((prefix + "_report.json").c_str());
  }

  // ---- feature-size histogram: 2|f| sampled over the interior
  {
    // Solid sphere R=0.5: analytic mean of 2(R-r) over the ball is R/2 = 0.25,
    // max is 2R = 1.0, volume ~ 4/3 pi r^3.
    const Sphere sphere(0.5f);
    FeatureHistogramOptions o;
    o.resolution = 48;
    o.bins = 20;
    o.max_feature = 1.5f;
    const Aabb box(Vec3(-0.6f, -0.6f, -0.6f), Vec3(0.6f, 0.6f, 0.6f));
    const FeatureHistogram h = sample_feature_histogram(sphere, box, o);
    check(h.inside_samples > 0, "histogram finds interior samples");
    check(h.total_samples == 48 * 48 * 48, "histogram samples the full grid");
    nearly(h.mean_feature, 0.25f, 0.03f, "sphere mean 2|f| ~ R/2");
    nearly(h.max_feature, 1.0f, 0.05f, "sphere max 2|f| ~ 2R");
    nearly(h.solid_volume, 4.0f / 3.0f * 3.14159265f * 0.125f, 0.03f,
           "histogram solid volume ~ sphere volume");
    check(h.bins == 20 && h.counts.size() == 20, "histogram bin count");
    const float frac1 = feature_fraction_below(h, 1.0f);
    check(frac1 > 0.9f && frac1 <= 1.0f, "fraction below 2R is ~1");
    const float frac0 = feature_fraction_below(h, 0.0f);
    check(frac0 == 0.0f, "fraction below zero is zero");

    // Thin shell R_out=0.60, R_in=0.55, wall 0.05: no interior 2|f| exceeds the wall thickness.
    const Subtraction shell(std::make_shared<Sphere>(0.60f), std::make_shared<Sphere>(0.55f));
    FeatureHistogramOptions so;
    so.resolution = 56;
    so.max_feature = 0.20f;
    const Aabb sbox(Vec3(-0.7f, -0.7f, -0.7f), Vec3(0.7f, 0.7f, 0.7f));
    const FeatureHistogram sh = sample_feature_histogram(shell, sbox, so);
    check(sh.inside_samples > 0, "shell has interior volume");
    check(sh.max_feature <= 0.06f, "shell 2|f| never exceeds the wall thickness");
    check(feature_fraction_below(sh, 0.10f) > 0.99f, "shell is entirely thinner than 0.10");

    // CSV writer produces a header row with the expected columns.
    const std::string prefix = "printsdf_test_hist";
    check(write_feature_histogram(prefix, h, o), "histogram writes files");
    std::ifstream csv(prefix + "_histogram.csv");
    std::string header;
    std::getline(csv, header);
    check(header.find("volume_fraction") != std::string::npos, "csv header has volume_fraction");
    std::remove((prefix + "_histogram.csv").c_str());
    std::remove((prefix + "_histogram.txt").c_str());
  }

  // ---- opening volume: morphological erode -> dilate by a ball of radius r
  {
    OpeningVolumeOptions o;
    o.resolution = 48;

    // Solid sphere R=0.5: opening by r < R is identity (convex); r >= R empties it.
    const Sphere sphere(0.5f);
    const Aabb sbox(Vec3(-0.6f, -0.6f, -0.6f), Vec3(0.6f, 0.6f, 0.6f));
    const OpeningVolumeResult keep = opening_volume(sphere, sbox, 0.10f, o);
    nearly(keep.original_volume, 4.0f / 3.0f * 3.14159265f * 0.125f, 0.03f,
           "sphere original volume ~ 4/3 pi r^3");
    check(keep.removed_fraction < 0.06f, "small opening keeps the sphere");
    check(!keep.eroded_set_empty, "sphere is not fully eroded at r=0.10");
    const OpeningVolumeResult gone = opening_volume(sphere, sbox, 0.60f, o);
    check(gone.eroded_set_empty, "r >= R erodes the sphere away");
    check(gone.removed_fraction > 0.95f, "large opening removes the sphere");
    check(gone.opened_volume < 1e-4f, "opened volume is ~0");

    // Thin plate thickness 0.10: r > 0.05 removes it, r < 0.05 keeps it.
    const Box plate(Vec3(0.5f, 0.05f, 0.5f));
    const Aabb pbox(Vec3(-0.6f, -0.15f, -0.6f), Vec3(0.6f, 0.15f, 0.6f));
    const OpeningVolumeResult plate_gone = opening_volume(plate, pbox, 0.08f, o);
    check(plate_gone.eroded_set_empty, "plate thinner than 2r is fully eroded");
    check(plate_gone.removed_fraction > 0.95f, "thin plate removed by large r");
    const OpeningVolumeResult plate_keep = opening_volume(plate, pbox, 0.04f, o);
    check(plate_keep.removed_fraction < 0.15f, "plate survives small r");

    // Sphere with a thin protruding rod: an intermediate r removes the rod but keeps the sphere.
    auto rod = std::make_shared<Translate>(std::make_shared<Cylinder>(0.02f, 0.30f),
                                           Vec3(0.0f, 0.8f, 0.0f));
    const Union spike(std::vector<NodePtr>{std::make_shared<Sphere>(0.5f), rod});
    Aabb bbox = spike.aabb();
    bbox.lo = bbox.lo - Vec3(0.1f, 0.1f, 0.1f);
    bbox.hi = bbox.hi + Vec3(0.1f, 0.1f, 0.1f);
    OpeningVolumeOptions o96 = o;
    o96.resolution = 96;  // r must be above the cell size (~0.0125) to be resolvable
    const OpeningVolumeResult both = opening_volume(spike, bbox, 0.02f, o96);
    check(both.removed_fraction < 0.06f, "small r keeps sphere and rod");
    const OpeningVolumeResult rod_removed = opening_volume(spike, bbox, 0.05f, o);
    check(rod_removed.removed_fraction > 0.001f, "medium r removes the thin rod");
    check(rod_removed.removed_fraction < 0.30f, "medium r keeps the sphere");
    check(!rod_removed.eroded_set_empty, "sphere core survives");
    check(rod_removed.opened_volume < rod_removed.original_volume, "opening removes material");
  }

  // Part 2: the neural dataset writer must emit the part-1 surface table plus volume samples.
  {
    const auto sphere = std::make_shared<Sphere>(0.5f);
    const std::filesystem::path dir =
        std::filesystem::temp_directory_path() / "printsdf_dataset_test";
    std::filesystem::create_directories(dir);
    const std::string prefix = (dir / "sphere").string();
    DatasetOptions options;
    options.resolution = 24;
    options.uniform_samples = 120;
    options.near_surface_samples = 80;
    options.seed = 3;
    DatasetResult result;
    const bool wrote = write_dataset(prefix, *sphere, sphere->aabb(), "unit-test", options,
                                     &result);
    check(wrote, "dataset writer wrote its files");
    check(result.surface_vertices > 0, "dataset has surface rows");
    check(result.volume_points == 200, "dataset has the requested volume samples");

    std::ifstream surface(prefix + "_surface.csv");
    std::string header;
    std::getline(surface, header);
    check(header.rfind("vertex,x,y,z,distance,material,source", 0) == 0,
          "surface CSV keeps the part-1 header");
    std::ifstream volume(prefix + "_volume.csv");
    std::string vheader;
    std::getline(volume, vheader);
    check(vheader == "x,y,z,distance", "volume CSV header");
    std::size_t rows = 0;
    std::string line;
    while (std::getline(volume, line)) ++rows;
    check(rows == 200, "volume CSV row count matches the sample count");
    std::ifstream meta(prefix + "_dataset.json");
    std::string text((std::istreambuf_iterator<char>(meta)), std::istreambuf_iterator<char>());
    check(text.find("printsdf-neural-dataset/1") != std::string::npos,
          "dataset metadata identifies the format");
  }

  std::printf("%d checks, %d failures\n", checks, failures);
  if (failures == 0) std::printf("ALL TESTS PASSED\n");
  return failures == 0 ? 0 : 1;
}
