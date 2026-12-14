#include "check_viewer.h"
#include "viewer/frame.h"
#include "render/cpu_renderer.h"
#include "printsdf/scene.h"
#include <vector>
#include <algorithm>
using namespace printsdf;
int main() {
  ViewerState state;
  state.key('5');
  state.key('t');
  state.sculpt = true;
  Frame before({state, 1}, true);
  CHECK(state.paint(640, 500, false));
  Frame held({state, 2}, true);
  CHECK(held.view.painting && held.stats.risks != before.stats.risks);
  state.finish();
  CHECK(Frame({state, 3}, true).rgb == held.rgb);
  state.key('z');
  CHECK(Frame({state, 4}, true).rgb == before.rgb);
  for (int id = 0; id < 6; ++id) {
    auto scene = build_preset(Preset(id));
    Camera cam = orbit_camera(.9f, id == 5 ? -.7f : .4f, 2.2f);
    RenderSettings rs;
    rs.width = 160;
    rs.height = 90;
    int count = rs.width * rs.height;
    std::vector<unsigned char> base(count * 3), buf(count * 3);
    std::vector<Sample> pixels(count);
    RenderStats normal;
    render_cpu(*scene, cam, rs, base.data(), &normal);
    CHECK(normal.misses < count);
    const auto bounds = preset_bounds(Preset(id));
    rs.bounds = &bounds;
    RenderStats culled;
    render_cpu(*scene, cam, rs, buf.data(), &culled);
    CHECK(buf == base && culled.field_evaluations < normal.field_evaluations);
    for (auto m : {Mode::Normal, Mode::Thickness, Mode::Overhang}) {
      rs.heat.mode = m;
      rs.samples = pixels.data();
      RenderStats st;
      render_cpu_threaded(*scene, cam, rs, buf.data(), &st, 4);
      CHECK(st.misses == normal.misses && st.field_evaluations == culled.field_evaluations);
      int changed = 0;
      for (int i = 0; i < count; ++i) {
        float t;
        Vec3 n;
        auto d = camera_ray(cam, 160, 90, i % 160 + .5f, i / 160 + .5f);
        bool hit = raycast(*scene, cam.eye, d, 20, &t, &n);
        CHECK(hit == (pixels[i].status != Quality::Miss));
        bool same = std::equal(buf.begin() + i * 3, buf.begin() + i * 3 + 3, base.begin() + i * 3);
        if (!hit || m == Mode::Normal) CHECK(same);
        if (!same) ++changed;
      }
      if (m != Mode::Normal) CHECK(changed > 100);
      if ((id == 4 && m == Mode::Thickness) || (id == 5 && m == Mode::Overhang))
        CHECK(st.risks > 100);
    }
  }
}