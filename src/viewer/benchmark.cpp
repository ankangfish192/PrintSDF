#include "viewer/replay.h"
#include <cmath>
#include <fstream>
#include <iomanip>
#include <stdexcept>
namespace printsdf {
// Inject a fixed, continuous orbit into the same input, scheduling and present path.
// Time starts before input handling and ends after SDL_RenderPresent, not after CPU render.
void benchmark(App& a, const std::filesystem::path& dir) {
  std::filesystem::create_directories(dir);
  if (std::filesystem::exists(dir / "raw.csv"))
    throw std::runtime_error("Use a fresh benchmark directory");
  std::ofstream log(dir / "raw.csv");
  log.exceptions(std::ios::badbit | std::ios::failbit);
  log << std::fixed << std::setprecision(4)
      << "scene,mode,native,trial,kind,seq,ms,width,unknown,hits,cpu_ms\n";
  auto point = [&](SDL_EventType type, float x, float y) {
    float u, v;
    require_sdl(SDL_RenderCoordinatesToWindow(a.window.renderer, x, y, &u, &v));
    SDL_Event e{};
    e.type = type;
    if (type == SDL_EVENT_MOUSE_MOTION) {
      e.motion.x = u;
      e.motion.y = v;
    } else {
      e.button.x = u;
      e.button.y = v;
      e.button.button = SDL_BUTTON_RIGHT;
    }
    a.handle(e);
  };
  auto poll = [&] {
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
      if (e.type == SDL_EVENT_QUIT || e.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED)
        throw std::runtime_error("benchmark interrupted");
    }
  };
  auto settle = [&] {
    auto start = Clock::now();
    do {
      poll();
      a.tick();
      if (a.shown && !a.dirty && a.shown->view.version == a.seq && !a.shown->preview) return;
      SDL_Delay(1);
    } while (ms(start) < 15000);
    throw std::runtime_error("refinement timeout");
  };
  int ww, wh;
  require_sdl(SDL_GetWindowSizeInPixels(a.window.window, &ww, &wh));
  std::printf("output=%dx%d threads=8 deterministic orbit 60Hz\n", ww, wh);
  for (int native : {0, 1})
    for (int scene : {4, 5, 6})
      for (int mode : {0, 1, 2})
        for (int trial : {1, 2, 3}) {
          a.state = ViewerState{};
          a.native = bool(native);
          a.command(char('0' + scene), false);
          for (int j = 0; j < mode; ++j) a.command('t', false);
          a.dirty = true;
          settle();
          point(SDL_EVENT_MOUSE_BUTTON_DOWN, 640, 360);
          const auto start = Clock::now();
          auto row = [&](const char* kind, uint64_t seq, double time, const Frame* f = nullptr) {
            log << scene << ',' << mode << ',' << native << ',' << trial << ',' << kind << ','
                << seq << ',' << time << ',' << (f ? f->w : 0) << ',' << (f ? f->stats.unknown : 0)
                << ',' << (f ? f->stats.rays - f->stats.misses : 0) << ',' << (f ? f->render_ms : 0)
                << '\n';
          };
          int next = 0;
          double now = 0;
          while ((now = ms(start)) < 12000) {
            poll();
            int step = int(now * .06);
            bool input = step >= next;
            if (input) {
              next = step + 1;
              double phase = (step + 1) * .012;
              point(SDL_EVENT_MOUSE_MOTION, 640 + 180 * std::sin(phase),
                    360 + 133 * std::sin(phase * 1.7));
            }
            bool fresh = a.tick();
            double presented = ms(start);
            if (input) row("input", a.seq, now);
            if (fresh)
              row("frame", a.shown->view.version, presented, a.shown.get());
            else
              SDL_Delay(1);
          }
          auto release = Clock::now();
          point(SDL_EVENT_MOUSE_BUTTON_UP, 640, 360);
          settle();
          row("refined", a.seq, ms(release), a.shown.get());
          log.flush();
          std::printf("scene=%d mode=%d native=%d trial=%d done\n", scene, mode, native, trial);
          std::fflush(stdout);
        }
}
}  // namespace printsdf