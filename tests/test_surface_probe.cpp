#include "check_viewer.h"
#include "render/heat_palette.h"
#include "printsdf/scene.h"
#include "printsdf/primitives.h"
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
  opt.mode = Mode::Overhang;
  auto bridge = build_preset(Preset::kBridge);
  Vec3 top{0, .50f, 0}, bottom{0, .38f, 0};
  CHECK(!risky(probe(*bridge, top, bridge->normal(top), opt, false), opt));
  CHECK(risky(probe(*bridge, bottom, bridge->normal(bottom), opt, false), opt));
  CHECK(!risky({135, Quality::Valid}, opt));
  CHECK(!probe(plane, {}, {0, 0, 0}, opt, false).known());
}
