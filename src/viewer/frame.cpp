#include "viewer/frame.h"
namespace printsdf {
Frame::Frame(const Snapshot& snap, bool fast, bool native, const std::atomic<bool>* stop)
    : view(snap),
      preview(fast),
      w(fast && !native ? 320 : canvas_w),
      h(fast && !native ? 180 : canvas_h),
      rgb(w * h * 3),
      samples(w * h) {
  const auto start = Clock::now();
  RenderSettings rs;
  rs.width = w;
  rs.height = h;
  rs.heat = view.heat;
  rs.samples = samples.data();
  rs.preview = fast;
  rs.cancel = stop;
  // Do not clip custom deformations to a preset box.
  const Aabb bounds = scene_bounds(view.scene);
  if (view.scene.preset > 0 && view.scene.strokes.empty()) rs.bounds = &bounds;
  render_cpu_threaded(*build_scene(view.scene), view.camera, rs, rgb.data(), &stats, 8);
  render_ms = ms(start);
}
}  // namespace printsdf