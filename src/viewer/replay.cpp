#include "viewer/replay.h"
#include <fstream>
#include <stdexcept>
#include <cmath>
namespace printsdf {
namespace {
void check(bool ok, const char* msg) {
  if (!ok) throw std::runtime_error(msg);
}
// Synthetic input uses the real SDL queue. Coordinates start in logical space.
struct Replay {
  App& a;
  void send(SDL_Event e) {
    require_sdl(SDL_PushEvent(&e));
    a.pump();
    check(!a.quit, "window closed");
  }
  void key(char c, bool ctrl = false) {
    SDL_Event e{};
    e.type = SDL_EVENT_KEY_DOWN;
    e.key.key = c;
    e.key.mod = ctrl ? SDL_KMOD_CTRL : 0;
    e.key.scancode = SDL_GetScancodeFromKey(c, nullptr);
    send(e);
  }
  void mouse(SDL_EventType type, float x, float y, int button = SDL_BUTTON_LEFT) {
    SDL_Event e{};
    e.type = type;
    float u, v;
    require_sdl(SDL_RenderCoordinatesToWindow(a.window.renderer, x, y, &u, &v));
    if (type == SDL_EVENT_MOUSE_MOTION) {
      e.motion.x = u;
      e.motion.y = v;
    } else {
      e.button.x = u;
      e.button.y = v;
      e.button.button = button;
    }
    send(e);
  }
  void wait(bool preview = false) {
    auto start = Clock::now();
    do {
      a.pump();
      a.tick();
      check(!a.quit && ms(start) < 15000, "frame timeout");
      if (!a.dirty && a.shown && a.shown->view.version == a.seq && a.shown->preview == preview)
        return;
      SDL_Delay(1);
    } while (true);
  }
};
}  // namespace
void acceptance(App& a, const std::filesystem::path& dir) {
  std::filesystem::create_directories(dir);
  a.folder = dir;
  check(!std::filesystem::exists(dir / "scene.json"), "Use a new output directory");
  std::ofstream csv(dir / "frames.csv");
  csv.exceptions(std::ios::badbit | std::ios::failbit);
  csv << "name,version,scene,mode,width,height,painting,risk,unknown,x,y,value,status,eye_x,eye_y,"
         "eye_z,render_ms\n";
  Replay r{a};
  auto capture = [&](std::string name, bool preview = false) {
    r.wait(preview);
    auto& f = *a.shown;
    auto cam = f.view.camera.eye;
    auto s = f.at(a.x, a.y);
    draw(a.window, f, a.x, a.y, a.fps, a.notice, (dir / (name + ".bmp")).string());
    check(write_ppm((dir / (name + ".ppm")).string(), f.w, f.h, f.rgb.data()), "raw frame");
    csv << name << ',' << f.view.version << ',' << f.view.scene.preset << ','
        << int(f.view.heat.mode) << ',' << f.w << ',' << f.h << ',' << f.view.painting << ','
        << f.stats.risks << ',' << f.stats.unknown << ',' << a.x << ',' << a.y << ',' << s.value
        << ',' << int(s.status) << ',' << cam.x << ',' << cam.y << ',' << cam.z << ','
        << f.render_ms << std::endl;
    return s;
  };
  r.wait();
  r.mouse(SDL_EVENT_MOUSE_MOTION, 640, 500);
  capture("normal");
  r.key('5');
  r.key('t');
  auto t = capture("shell");
  check(t.known() && std::abs(t.value - .05f) < .0025f && risky(t, a.state.heat), "shell probe");
  r.key('-');
  r.key('-');
  auto u = capture("safe");
  check(t.value == u.value && !risky(u, a.state.heat), "threshold");
  r.key('=');
  r.key('=');
  r.key('4');
  r.key('\t');
  r.key('m');
  r.key('2');
  capture("cup");
  auto before = a.shown->rgb;
  r.mouse(SDL_EVENT_MOUSE_BUTTON_DOWN, 618, 412);
  capture("start", true);
  auto risks = a.shown->stats.risks;
  for (int x = 630; x <= 690; x += 12) {
    r.mouse(SDL_EVENT_MOUSE_MOTION, float(x), 412);
    r.wait(true);
  }
  capture("held", true);
  check(a.shown->view.painting && a.drag && risks != a.shown->stats.risks,
        "no risk update while held");
  auto preview = scene_to_json(a.shown->view.scene);
  r.mouse(SDL_EVENT_MOUSE_BUTTON_UP, 690, 412);
  capture("refined");
  check(a.state.params.strokes.size() == 2 && scene_to_json(a.state.params) == preview &&
            before != a.shown->rgb,
        "mirror commit");
  auto cut = a.shown->rgb;
  r.key('z');
  capture("undo");
  check(a.shown->rgb == before, "undo");
  r.key('y', true);
  capture("redo");
  check(a.shown->rgb == cut, "redo");
  r.key('s');
  r.key('x');
  r.key('o');
  capture("reload");
  // Existing v4 JSON rounds stroke coordinates to six significant digits. Require
  // an identical serialized model and bounded RGB quantization on every channel.
  check(scene_to_json(a.state.params) == preview, "scene round trip");
  for (size_t i = 0; i < cut.size(); ++i)
    check(std::abs(int(cut[i]) - a.shown->rgb[i]) <= 5, "reload color drift");
  // Toolbar buttons feed the same command path as keyboard input.
  const auto mode0 = a.state.heat.mode;
  r.mouse(SDL_EVENT_MOUSE_MOTION, 641, 616);
  r.mouse(SDL_EVENT_MOUSE_BUTTON_DOWN, 641, 616);
  r.mouse(SDL_EVENT_MOUSE_BUTTON_UP, 641, 616);
  check(int(a.state.heat.mode) != int(mode0), "toolbar map");
  for (int i = 0; i < 2; ++i) {
    r.mouse(SDL_EVENT_MOUSE_BUTTON_DOWN, 641, 616);
    r.mouse(SDL_EVENT_MOUSE_BUTTON_UP, 641, 616);
  }
  check(a.state.heat.mode == mode0, "toolbar map cycle");
  r.key('\t');
  r.mouse(SDL_EVENT_MOUSE_BUTTON_DOWN, 543, 616);
  r.mouse(SDL_EVENT_MOUSE_BUTTON_UP, 543, 616);
  check(a.state.params.preset == 6 && !a.state.editing(), "toolbar preset");
  r.mouse(SDL_EVENT_MOUSE_BUTTON_DOWN, 341, 616);
  r.mouse(SDL_EVENT_MOUSE_BUTTON_UP, 341, 616);
  check(a.state.params.preset == 4, "toolbar cup");
  r.key('\t');
  r.key('x');
  r.key('m');
  r.key('1');
  std::ofstream drag(dir / "drag.csv");
  drag.exceptions(std::ios::badbit | std::ios::failbit);
  drag << "ms,version,points,risk\n";
  const auto begin = Clock::now();
  r.mouse(SDL_EVENT_MOUSE_BUTTON_DOWN, 486, 472);
  int step = 0;
  while (ms(begin) < 2000) {
    const int i = int(ms(begin) / 20);
    if (i >= step) {
      r.mouse(SDL_EVENT_MOUSE_MOTION, 486.f + 3.08f * i, 472);
      step = i + 1;
    }
    if (a.tick() && a.shown->view.painting) {
      const auto& s = a.shown->view;
      drag << ms(begin) << ',' << s.version << ',' << s.scene.strokes.back().path.size() << ','
           << a.shown->stats.risks << '\n';
    }
    SDL_Delay(1);
  }
  capture("adding", true);
  r.mouse(SDL_EVENT_MOUSE_BUTTON_UP, 794, 472);
  capture("added");
  check(a.shown->rgb != before && a.state.params.add_count() > 0, "add");
  r.key('\t');
  r.key('6');
  r.key('t');
  r.mouse(SDL_EVENT_MOUSE_MOTION, 640, 180);
  capture("bridge_top");
  r.mouse(SDL_EVENT_MOUSE_BUTTON_DOWN, 640, 380);
  r.mouse(SDL_EVENT_MOUSE_MOTION, 720, 251);
  r.mouse(SDL_EVENT_MOUSE_BUTTON_UP, 720, 251);
  capture("bridge_bottom");
  check(a.shown->stats.risks > 100, "bridge underside");
  require_sdl(SDL_SetWindowSize(a.window.window, 900, 640));
  require_sdl(SDL_SyncWindow(a.window.window));
  // The WM/DXGI swapchain applies the new scale asynchronously: wait until the
  // logical->window coordinate round trip is identity before trusting either.
  for (int settle = 0; settle < 50; ++settle) {
    float u = 0, v = 0, px = -1, py = -1;
    SDL_RenderCoordinatesToWindow(a.window.renderer, 640, 360, &u, &v);
    SDL_RenderCoordinatesFromWindow(a.window.renderer, u, v, &px, &py);
    if (std::fabs(px - 640) < 0.5f && std::fabs(py - 360) < 0.5f) break;
    a.pump();
    SDL_Delay(10);
  }
  r.key('n');
  r.key('1');
  r.mouse(SDL_EVENT_MOUSE_MOTION, 640, 360);
  capture("resize");
  check(std::abs(a.x - 640) < 1 && std::abs(a.y - 360) < 1 && a.shown->at(a.x, a.y).known(),
        "DPI pick");
  SDL_Event wheel{};
  wheel.type = SDL_EVENT_MOUSE_WHEEL;
  wheel.wheel.y = 1;
  const float distance = a.state.distance;
  r.send(wheel);
  r.wait();
  check(a.state.distance < distance && a.shown->at(640, 360).known(), "zoom");
  for (int j = 0; j < 25; ++j) {
    r.key('t');
    a.tick();
  }
  r.key('z');
  r.key('n');
  r.key('e');
  const auto imp_obj = dir / "out.obj";
  check(std::filesystem::exists(imp_obj), "export obj for import");
  {
    const std::lock_guard<std::mutex> lock(a.import_mutex);
    a.import_request = imp_obj.string();
  }
  a.tick();
  check(a.importing, "import phase 1");
  a.tick();
  check(!a.importing && a.state.params.preset == 0 && a.state.params.import_path == imp_obj.string(),
        "import phase 2");
  r.wait();
  check(a.shown->at(640, 360).known() && a.shown->stats.misses * 10 > a.shown->stats.rays * 7,
        "imported sphere silhouette");
  std::filesystem::remove(imp_obj);
  std::filesystem::remove(dir / "out.stl");
  r.key('4');
  r.key('\t');
  r.mouse(SDL_EVENT_MOUSE_BUTTON_DOWN, 640, 440);
  r.wait(true);
  check(a.shown->view.painting, "stress brush");
  require_sdl(SDL_SetWindowSize(a.window.window, 960, 540));
  for (int settle = 0; settle < 50; ++settle) {
    float u = 0, v = 0, px = -1, py = -1;
    SDL_RenderCoordinatesToWindow(a.window.renderer, 640, 360, &u, &v);
    SDL_RenderCoordinatesFromWindow(a.window.renderer, u, v, &px, &py);
    if (std::fabs(px - 640) < 0.5f && std::fabs(py - 360) < 0.5f) break;
    a.pump();
    SDL_Delay(10);
  }
  SDL_Event lost{};
  lost.type = SDL_EVENT_WINDOW_FOCUS_LOST;
  r.send(lost);
  check(!a.state.builder.active() && !a.drag, "lost focus");
  r.wait();
  check(a.shown->view.heat.mode == Mode::Normal, "stale frame");
  r.key('t');
  a.tick();
  SDL_Event close{};
  close.type = SDL_EVENT_QUIT;
  require_sdl(SDL_PushEvent(&close));
  a.pump();
  check(a.quit, "quit");
  std::puts("ACCEPTANCE PASS");
}
}  // namespace printsdf