#pragma once
#include "viewer/viewer_state.h"
#include <chrono>
#include <cstdint>
namespace printsdf {
using Clock = std::chrono::steady_clock;
inline double ms(Clock::time_point a, Clock::time_point b = Clock::now()) {
  return std::chrono::duration<double, std::milli>(b - a).count();
}
struct Snapshot {
  SceneParams scene;
  Camera camera;
  HeatOptions heat;
  StrokeBuildOptions brush;
  bool painting, editing, help;
  uint64_t version;
  Clock::time_point input;
  Snapshot(const ViewerState& s, uint64_t id, Clock::time_point time = Clock::now())
      : scene(s.effective()),
        camera(s.camera()),
        heat(s.heat),
        brush(s.brush),
        painting(s.builder.active()),
        editing(s.editing()),
        help(s.help),
        version(id),
        input(time) {
    if (painting) brush.kind = s.builder.stroke().kind;
  }
};
struct Frame {
  Snapshot view;
  bool preview;
  int w, h;
  std::vector<unsigned char> rgb;
  std::vector<Sample> samples;
  RenderStats stats;
  double render_ms;
  Frame(const Snapshot&, bool preview, bool native = false,
        const std::atomic<bool>* stop = nullptr);
  Sample at(float x, float y) const {
    if (!(x >= 0 && x < canvas_w && y >= 0 && y < canvas_h)) return {};
    return samples[int(y * h / canvas_h) * w + int(x * w / canvas_w)];
  }
};
}  // namespace printsdf