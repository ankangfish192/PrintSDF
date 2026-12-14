#include "viewer/heat_hud.h"
#include "render/heat_palette.h"
#include "viewer/toolbar.h"
#include <cstdio>
namespace printsdf {
namespace {
constexpr int ink = 0x101d2a, white = 0xf1f7ff, muted = 0xb5c8dc, accent = 0x72edd3;
struct Overlay {
  SDL_Renderer* r;
  void color(int c) {
    require_sdl(SDL_SetRenderDrawColor(r, (c >> 16) & 255, (c >> 8) & 255, c & 255, 255));
  }
  void box(float x, float y, float w, float h, int c) {
    color(c);
    SDL_FRect rect{x, y, w, h};
    require_sdl(SDL_RenderFillRect(r, &rect));
  }
  template <class... A>
  void text(float x, float y, int c, const char* fmt, A... args) {
    char s[160];
    if constexpr (sizeof...(args)) std::snprintf(s, sizeof s, fmt, args...);
    else std::snprintf(s, sizeof s, "%s", fmt);
    color(c);
    require_sdl(SDL_SetRenderScale(r, 1.5f, 1.5f));
    require_sdl(SDL_RenderDebugText(r, x / 1.5f, y / 1.5f, s));
    require_sdl(SDL_SetRenderScale(r, 1, 1));
  }
};
}  // namespace
void draw(Window& w, const Frame& f, float x, float y, double fps, const std::string& notice,
          const std::string& path) {
  w.upload(f.rgb, f.w, f.h);
  Overlay p{w.renderer};
  const auto& v = f.view;
  auto o = v.heat;
  auto s = f.at(x, y);
  auto b = v.brush;
  const char* mode[] = {"Shaded", "Thickness", "Overhang"};
  p.box(0, 0, 1280, 50, ink);
  p.box(20, 14, 6, 22, accent);
  p.text(40, 20, white, "PrintSDF");
  p.text(180, 20, muted, "%d / %s", v.scene.preset,
         v.scene.preset ? preset_name(Preset(v.scene.preset - 1)) : "Custom");
  p.text(455, 20, accent, "T  %s", mode[int(o.mode)]);
  p.text(760, 20, white, "%s   %dx%d", f.preview ? "Preview" : "Refined", f.w, f.h);
  p.text(1040, 20, muted, "%4.1f fps  %4.0f ms", fps, f.render_ms);
  if (o.mode != Mode::Normal) {
    bool thin = o.mode == Mode::Thickness;
    float limit = thin ? o.thin : 90 + o.angle, maximum = thin ? 3 * limit : 180;
    p.box(970, 76, 290, 236, ink);
    p.box(970, 76, 290, 3, accent);
    p.text(990, 98, accent, "%s", thin ? "NORMAL CHORD / u" : "OVERHANG / +Y");
    if (thin)
      p.text(990, 129, white, "Risk < %.2f u   -/=", limit);
    else
      p.text(990, 129, white, "> %.0f deg (+%.0f) -/=", limit, o.angle);
    for (int i = 0; i < 250; ++i) {
      auto col = palette({maximum * i / 249, Quality::Valid}, o);
      p.box(990 + i, 160, 1, 14,
            int(col.x * 255) * 65536 + int(col.y * 255) * 256 + int(col.z * 255));
    }
    p.box(990 + 249 * limit / maximum, 155, 2, 24, white);
    p.text(990, 186, muted, "0");
    p.text(1155, 186, muted, thin ? "%.2f+" : "%.0f deg", maximum);
    p.box(990, 217, 12, 12, 0x9e9e9e);
    p.text(1014, 217, muted, "Unknown");
    p.box(1130, 217, 12, 12, 0xe01f19);
    p.text(1154, 217, white, "Risk");
    const char* reasons[] = {"--",      "",           "bad normal", "no entry",
                             "no exit", "step limit", "invalid"};
    if (!s.known())
      p.text(990, 268, white, "Hit: %s", reasons[int(s.status)]);
    else
      p.text(990, 268, white, thin ? "%.4f u  / %s" : "%.1f deg  / %s", s.value,
             risky(s, o) ? "RISK" : "OK");
  }
  p.box(0, 666, 1280, 54, ink);
  p.text(22, 687, accent, "%s", v.painting ? "PAINTING" : v.editing ? "SCULPT" : "ORBIT");
  p.text(156, 687, white, "%s  %s / %s   R %.2f  K %.2f   %s %s", b.kind ? "Cut" : "Add",
         brush_shape_name(BrushShape(b.shape)), brush_style_name(BrushStyle(b.style)), b.radius,
         b.blend, b.space ? "View" : "Surface", v.scene.symmetry ? "Mirror" : "");
  p.text(970, 687, muted, "Tab  Sculpt    H  Help");
  p.box(0, 594, 1280, 72, ink);
  for (int i = 0; i < toolbar_count(); ++i) {
    auto r = toolbar_rect(i);
    auto b = toolbar_button(i);
    bool hover = x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
    bool active = (b.key >= '1' && b.key <= '6' && v.scene.preset == b.key - '0') ||
                  (b.key == 't' && o.mode != Mode::Normal) ||
                  (b.key == '\t' && (v.editing || v.painting)) ||
                  (b.key == 'm' && v.scene.symmetry) || (b.key == 'h' && v.help);
    bool dim = (b.key == '-' || b.key == '=') && o.mode == Mode::Normal;
    p.box(r.x, r.y, r.w, r.h, hover ? 0x27455f : 0x1b2f45);
    if (active) p.box(r.x, r.y, r.w, 2, accent);
    p.text(r.x + 7, r.y + 8, active ? accent : hover ? white : dim ? 0x51637a : muted, "%s", b.label);
  }
  if (v.help) {
    p.box(20, 76, 415, 315, ink);
    const char* lines[] = {
        "CONTROLS  /  H to hide",      "0-6  Scene    B  Base mode",  "T  Cycle map   N  Shaded",
        "Tab / Space  Sculpt",         "1/2 Add/Cut    Ctrl Invert",  "3/4 Shape/Style  V Space",
        "[] Radius   , . Strength",    "M Mirror    X Clear",         "Z Undo      Ctrl+Y Redo",
        "I Import S Save O Load E Exp", "R/Alt drag Orbit  Wheel Zoom"};
    int j = 0;
    for (auto l : lines) {
      p.text(40, 97 + 25 * j, j == 0 ? accent : white, "%s", l);
      ++j;
    }
  }
  if (!notice.empty()) {
    p.box(20, 548, 675, 40, ink);
    p.text(35, 562, accent, "%.52s", notice.c_str());
  }
  if (x >= 0 && y >= 0 && x < canvas_w && y < canvas_h) {
    p.box(x - 6, y, 13, 1, white);
    p.box(x, y - 6, 1, 13, white);
  }
  w.present(path);
}
}  // namespace printsdf