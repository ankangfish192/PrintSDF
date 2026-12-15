#include "viewer/app.h"
#include "viewer/toolbar.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
namespace printsdf {
namespace {
// The SDL debug font is ASCII-only: replace non-ASCII bytes (e.g. a Chinese folder name),
// collapse runs, and keep the tail so the filename stays visible within the 52-char notice.
std::string display_path(const std::filesystem::path& p, std::size_t keep) {
  const std::string raw = p.lexically_normal().string();
  std::string s;
  for (unsigned char ch : raw) {
    const char c = (ch >= 0x80 || ch < 0x20) ? '?' : static_cast<char>(ch);
    if (c == '?' && !s.empty() && s.back() == '?') continue;
    s.push_back(c);
  }
  if (s.size() > keep) s = "..." + s.substr(s.size() - (keep - 3));
  return s;
}
}  // namespace

void App::command(char k, bool ctrl) {
  char old = confirmation;
  confirmation = 0;
  notice.clear();
  if (k == 's' || k == 'e' || k == 'o') {
    if (state.builder.active()) {
      notice = "Finish stroke first";
      return;
    }
    try {
      bool save = k == 's';
      bool exists = save ? std::filesystem::exists(folder / "scene.json")
                         : std::filesystem::exists(folder / "out.obj") ||
                               std::filesystem::exists(folder / "out.stl");
      if (k != 'o' && exists && old != k) {
        confirmation = k;
        notice = save ? "Press S again to replace scene.json"
                      : "Press E again to replace out.obj / out.stl";
        return;
      }
      bool ok = k == 'o' ? state.load(folder)
                : save   ? state.save(folder, old == k)
                         : state.export_mesh(folder, old == k);
      const auto abs_scene = std::filesystem::absolute(folder / "scene.json");
      const auto abs_dir = std::filesystem::absolute(folder);
      notice = !ok        ? "File operation failed"
               : k == 'o' ? "Loaded " + display_path(abs_scene, 44)
               : save     ? "Saved " + display_path(abs_scene, 44)
                          : "Exported " + display_path(abs_dir, 32) + " out.obj/stl";
      if (ok) std::printf("%s\n", notice.c_str());
    } catch (const std::exception&) {
      notice = "File operation failed";
    }
  } else if (k == 'i') {
    if (state.builder.active())
      notice = "Finish stroke first";
    else
      open_import_dialog();
  } else
    state.key(k, ctrl);
}
void App::open_import_dialog() {
  SDL_DialogFileFilter filters[] = {{"Triangle mesh", "obj;stl"}, {"All files", "*"}};
  SDL_ShowOpenFileDialog(
      [](void* ud, const char* const* files, int) {
        auto* app = static_cast<App*>(ud);
        const std::lock_guard<std::mutex> lock(app->import_mutex);
        if (files && files[0]) app->import_request = files[0];
      },
      this, window.window, filters, 2, nullptr, false);
}
void App::handle(SDL_Event e) {
  auto move = [&](float a, float b) {
    if (hidden) return false;
    float px, py;
    if (!SDL_RenderCoordinatesFromWindow(window.renderer, a, b, &px, &py)) return false;
    x = px;
    y = py;
    redraw = true;
    return true;
  };
  switch (e.type) {
    case SDL_EVENT_QUIT:
    case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
      quit = true;
      break;
    case SDL_EVENT_WINDOW_MINIMIZED:
      hidden = true;
      [[fallthrough]];
    case SDL_EVENT_WINDOW_FOCUS_LOST:
    case SDL_EVENT_WINDOW_MOUSE_LEAVE:
      confirmation = 0;
      notice.clear();
      drag = 0;
      x = y = -1;
      state.cancel();
      dirty = true;
      break;
    case SDL_EVENT_WINDOW_RESTORED:
      hidden = false;
      [[fallthrough]];
    case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
    case SDL_EVENT_WINDOW_RESIZED:
    case SDL_EVENT_WINDOW_EXPOSED:
      redraw = true;
      break;
    case SDL_EVENT_KEY_UP:
      if (e.key.scancode == SDL_SCANCODE_SPACE) {
        state.space = false;
        state.finish();
        drag = 0;
        dirty = true;
      }
      break;
    case SDL_EVENT_KEY_DOWN: {
      if (e.key.repeat) break;
      dirty = true;
      auto sc = e.key.scancode;
      bool ctrl = e.key.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI);
      if (sc == SDL_SCANCODE_ESCAPE) {
        if (state.builder.active()) {
          state.cancel();
          drag = 0;
        } else
          quit = true;
        break;
      }
      if (sc == SDL_SCANCODE_SPACE) {
        state.space = true;
        break;
      }
      if (sc == SDL_SCANCODE_TAB) {
        command('\t', false);
        break;
      }
      if (sc == SDL_SCANCODE_MINUS || sc == SDL_SCANCODE_EQUALS) {
        command(sc == SDL_SCANCODE_MINUS ? '-' : '=', false);
        break;
      }
      if (e.key.key <= 127) {
        char key = char(e.key.key);
        if (key == 'z' && ctrl && (e.key.mod & SDL_KMOD_SHIFT)) key = 'y';
        if (key == 'z' && state.builder.active()) drag = 0;
        command(key, ctrl);
      }
      break;
    }
    case SDL_EVENT_MOUSE_BUTTON_DOWN: {
      if (drag || !move(e.button.x, e.button.y) || x < 0 || x >= canvas_w || y < 0 || y >= canvas_h)
        break;
      if (e.button.button == SDL_BUTTON_LEFT && !state.builder.active()) {
        if (int hit = toolbar_hit(x, y); hit >= 0) {
          press_toolbar(hit);
          dirty = true;
          break;
        }
      }
      drag = e.button.button;
      confirmation = 0;
      notice.clear();
      if (drag == SDL_BUTTON_LEFT && state.editing()) {
        // Alt+left drag orbits while sculpting: trackpads have no right button.
        if (SDL_GetModState() & SDL_KMOD_ALT) break;
        dirty = state.paint(x, y, SDL_GetModState() & SDL_KMOD_CTRL) || dirty;
        if (!state.builder.active()) drag = 0;
      }
      break;
    }
    case SDL_EVENT_MOUSE_MOTION: {
      float ox = x, oy = y;
      if (!move(e.motion.x, e.motion.y) || !drag) break;
      if (state.builder.active()) {
        dirty = state.paint(x, y, false) || dirty;
      } else {
        state.yaw += (x - ox) * .008f;
        state.pitch = std::clamp(state.pitch + (y - oy) * .008f, -1.45f, 1.45f);
        dirty = true;
      }
      break;
    }
    case SDL_EVENT_MOUSE_BUTTON_UP:
      if (drag == e.button.button) {
        state.finish();
        drag = 0;
        dirty = true;
      }
      break;
    case SDL_EVENT_MOUSE_WHEEL:
      if (state.builder.active()) break;
      state.distance = std::clamp(
          state.distance *
              std::exp((e.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? .1f : -.1f) * e.wheel.y),
          1.2f, 8.f);
      dirty = true;
      break;
  }
}
void App::press_toolbar(int index) {
  auto b = toolbar_button(index);
  if (b.key >= '1' && b.key <= '6' && state.editing()) command('\t', false);
  command(b.key, b.ctrl);
}
void App::pump() {
  SDL_Event e;
  for (int i = 0; i < 128 && SDL_PollEvent(&e); ++i) handle(e);
}
bool App::tick() {
  if (hidden || quit) return false;
  if (!importing) {
    const std::lock_guard<std::mutex> lock(import_mutex);
    pending_import = std::move(import_request);
    import_request.clear();
  }
  if (!pending_import.empty() && !importing) {
    // Two-phase: show the notice first, convert (blocking) on the next tick.
    importing = true;
    notice = "Importing " + pending_import.substr(pending_import.find_last_of("/\\") + 1) + " ...";
    redraw = true;
  } else if (importing) {
    std::string request = std::move(pending_import);
    pending_import.clear();
    importing = false;
    dirty = true;
    notice = state.import_model(request)
                 ? "Imported " + request.substr(request.find_last_of("/\\") + 1)
                 : "Import failed: need a closed triangular OBJ or binary STL";
  }
  if (dirty) {
    changed = Clock::now();
    bool fast = seq != 0;
    queue.submit({state, ++seq, changed}, fast, native);
    dirty = false;
    refine = fast;
  } else if (refine && !drag && ms(changed) >= 150) {
    queue.submit({state, seq, changed}, false);
    refine = false;
  }
  auto result = queue.take();
  bool fresh = bool(result);
  if (fresh) {
    auto now = Clock::now();
    double delta = ms(last, now);
    fps = delta > 500 ? 0 : 1000 / std::max(1., delta);
    last = now;
    shown = std::move(result);
  }
  if ((fresh || redraw) && shown) {
    draw(window, *shown, x, y, fps, notice);
    redraw = false;
  }
  return fresh;
}
}  // namespace printsdf