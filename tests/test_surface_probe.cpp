#include "check_viewer.h"
#include "render/heat_palette.h"
#include "printsdf/scene.h"
#include "printsdf/primitives.h"
#include <cmath>
#include <limits>
using namespace printsdf;
int main() {
  HeatOptions opt;
  opt.mode = Mode::Thickness;
  auto verify = [&](Preset id, Vec3 p, float expected) {
    auto node = build_preset(id);
    for (bool quick : {false, true}) {
      auto s = probe(*node, p, node->normal(p), opt, quick);
      std::printf("expected %.5f measured %.5f known=%d\n", expected, s.value, int(s.known()));
      CHECK(s.known() && std::abs(s.value - expected) < expected * 0.05f);
    }
  };
  verify(Preset::kSphere, {0.6007f, 0, 0}, 1.2f);
  verify(Preset::kBox, {0.5f, 0, 0}, 1);
  verify(Preset::kBox, {0, .35f, 0}, .7f);
  verify(Preset::kBox, {0, 0, .4f}, .8f);
  verify(Preset::kThinShell, {0, -.6008f, 0}, .05f);
  auto shell = build_preset(Preset::kThinShell);
  Vec3 side{0, -.6f, 0};
  if (shell->eval(side) > 0.01f) side = -side;
  const auto t = probe(*shell, side, shell->normal(side), opt, false);
  CHECK(t.known() && risky(t, opt));
  opt.thin = .04f;
  CHECK(!risky(t, opt));
  CHECK(!risky({opt.thin, Quality::Valid}, opt));
  CHECK(palette(t, opt).y > palette({.025f, Quality::Valid}, opt).y);
  CHECK(palette({}, opt).x == palette({}, opt).y);
  CHECK(!probe(*shell, side, {}, opt, false).known());
  Plane plane({0, 1, 0}, 0);
  CHECK(!probe(plane, {}, {0, 1, 0}, opt, false).known());

  // Palette v2 contracts: binary risk preserved, soft threshold transition,
  // nonlinear safe-zone detail near threshold, and rich Oklab chroma throughout.
  opt.mode = Mode::Thickness;
  opt.thin = .06f;
  CHECK(!risky({.0603f, Quality::Valid}, opt) && risky({.0597f, Quality::Valid}, opt));
  CHECK(length(palette({.0603f, Quality::Valid}, opt) - palette({.0597f, Quality::Valid}, opt)) <
        .08f);
  const Vec3 mild_risk = palette({.95f * opt.thin, Quality::Valid}, opt);
  const Vec3 deep_risk = palette({.50f * opt.thin, Quality::Valid}, opt);
  CHECK(mild_risk.y > deep_risk.y + .18f);
  const float near_span =
      length(palette({opt.thin, Quality::Valid}, opt) - palette({1.5f * opt.thin, Quality::Valid}, opt));
  const float far_span = length(palette({2.5f * opt.thin, Quality::Valid}, opt) -
                                palette({3.0f * opt.thin, Quality::Valid}, opt));
  CHECK(near_span > 1.8f * far_span && far_span > .08f);
  const Vec3 thick_col = palette({3.0f * opt.thin, Quality::Valid}, opt);
  const Vec3 mid_col = palette({1.5f * opt.thin, Quality::Valid}, opt);
  CHECK(thick_col.z > thick_col.x + .4f && thick_col.z > thick_col.y);
  CHECK(mid_col.y > mid_col.x && mid_col.y > mid_col.z);
  CHECK(deep_risk.x > deep_risk.y + .5f && deep_risk.x > deep_risk.z + .5f);
  for (int i = 0; i <= 32; ++i) {
    const Vec3 c = palette({3.0f * opt.thin * float(i) / 32.f, Quality::Valid}, opt);
    CHECK(c.x >= 0.f && c.x <= 1.f && c.y >= 0.f && c.y <= 1.f && c.z >= 0.f && c.z <= 1.f);
    CHECK(max_component(c) - min_component(c) > .35f);
  }
  const Vec3 nan_col = palette({std::numeric_limits<float>::quiet_NaN(), Quality::Valid}, opt);
  CHECK(std::abs(nan_col.x - .62f) < 1e-5f && nan_col.x == nan_col.y && nan_col.y == nan_col.z);

  opt.mode = Mode::Overhang;
  opt.angle = 45.f;
  auto bridge = build_preset(Preset::kBridge);
  Vec3 top{0, .50f, 0}, bottom{0, .38f, 0};
  CHECK(!risky(probe(*bridge, top, bridge->normal(top), opt, false), opt));
  CHECK(risky(probe(*bridge, bottom, bridge->normal(bottom), opt, false), opt));
  CHECK(!risky({135, Quality::Valid}, opt));
  CHECK(!risky({134.5f, Quality::Valid}, opt) && risky({135.5f, Quality::Valid}, opt));
  CHECK(length(palette({134.5f, Quality::Valid}, opt) - palette({135.5f, Quality::Valid}, opt)) <
        .08f);
  for (int i = 0; i <= 36; ++i) {
    const Vec3 c = palette({5.f * float(i), Quality::Valid}, opt);
    CHECK(c.x >= 0.f && c.x <= 1.f && c.y >= 0.f && c.y <= 1.f && c.z >= 0.f && c.z <= 1.f);
    CHECK(max_component(c) - min_component(c) > .35f);
  }
  CHECK(!probe(plane, {}, {0, 0, 0}, opt, false).known());
}
