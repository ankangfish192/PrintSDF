// Interactive viewer: Win32 + threaded software sphere tracer + stroke sculpting (P1).
//
// Two modes
//   ORBIT  (default) : left drag rotates, wheel zooms, 1..6 pick a preset, 0 custom base
//   SCULPT (Tab, or hold Space) : left drag paints a continuous stroke, right/middle drag still orbits
//
// Brushes (SCULPT mode): 1 = Build (add), 2 = Carve. Hold Ctrl to invert while painting.
// Controls: [ ] brush radius, , . strength, Z undo, Ctrl+Y redo, M presets->custom, E export,
//           S save, O reload, H help, D debug stroke (synthetic stroke, used by the test script)
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

// windows.h defines min/max as macros unless NOMINMAX is set; that breaks every std::max below.
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <windowsx.h>
#include <cstddef>
#include <utility>

#include "printsdf/json.h"
#include "printsdf/mesh.h"
#include "printsdf/scene.h"
#include "printsdf/stroke_builder.h"
#include "render/cpu_renderer.h"

using namespace printsdf;

namespace {

constexpr int kRenderWidth = 512;
constexpr int kRenderHeight = 384;

enum class Tool { kBuild = 0, kCarve = 1 };
enum class Mode { kOrbit, kSculpt };

struct AppState {
  SceneParams params;
  Mode mode = Mode::kOrbit;
  bool space_held = false;

  float yaw = 0.9f;
  float pitch = 0.45f;
  float distance = 3.1f;

  Tool tool = Tool::kBuild;
  int brush_shape = 0;   // BrushShape
  int brush_style = 0;   // BrushStyle
  int brush_space = 0;   // BrushSpace: 0 surface, 1 view
  float brush_radius = 0.14f;
  float brush_strength = 0.06f;   // blend width

  int mouse_x = kRenderWidth / 2;
  int mouse_y = kRenderHeight / 2;
  bool hover_hit = false;
  bool drawing = false;
  StrokeBuilder builder;

  std::vector<SceneParams> undo;
  std::vector<SceneParams> redo;

  bool show_help = true;
  bool dirty = true;
  double last_frame_ms = 0.0;

  std::vector<unsigned char> rgb;
  RenderStats stats;
  std::string last_action;
  double action_time = 0.0;
};

AppState g_app;
BITMAPINFO g_bmi{};

double now_seconds() { return static_cast<double>(GetTickCount64()) / 1000.0; }
bool ctrl_down() { return (GetKeyState(VK_CONTROL) & 0x8000) != 0; }
bool sculpt_active(const AppState& a) { return a.mode == Mode::kSculpt || a.space_held; }

void set_action(AppState& app, const std::string& text) {
  app.last_action = text;
  app.action_time = now_seconds();
}

void set_action(AppState& app, const char* text) { set_action(app, std::string(text)); }

// The scene that should be displayed/exported: committed strokes plus the in-progress preview.
SceneParams effective_params(const AppState& app) {
  if (!app.drawing || !app.builder.active()) return app.params;
  const Stroke& preview = app.builder.stroke();
  if (preview.path.empty()) return app.params;
  SceneParams p = app.params;
  p.strokes.push_back(preview);
  return p;
}

NodePtr current_scene(const AppState& app) { return build_scene(effective_params(app)); }

Camera current_camera(const AppState& app) { return orbit_camera(app.yaw, app.pitch, app.distance); }

void push_undo(AppState& app) {
  app.undo.push_back(app.params);
  if (app.undo.size() > 64) app.undo.erase(app.undo.begin());
  app.redo.clear();
}

void render_frame(AppState& app) {
  const auto scene = current_scene(app);
  const Camera cam = current_camera(app);
  RenderSettings rs;
  rs.width = kRenderWidth;
  rs.height = kRenderHeight;
  LARGE_INTEGER freq, t0, t1;
  QueryPerformanceFrequency(&freq);
  QueryPerformanceCounter(&t0);
  render_cpu_threaded(*scene, cam, rs, app.rgb.data(), &app.stats, 6);
  QueryPerformanceCounter(&t1);
  app.last_frame_ms =
      1000.0 * static_cast<double>(t1.QuadPart - t0.QuadPart) / static_cast<double>(freq.QuadPart);
  app.dirty = false;
}

void blit(HDC dc, HWND hwnd, AppState& app) {
  RECT rc;
  GetClientRect(hwnd, &rc);
  const int w = rc.right - rc.left, h = rc.bottom - rc.top;
  if (w <= 0 || h <= 0) return;
  static std::vector<unsigned char> bgra;
  bgra.resize(static_cast<std::size_t>(kRenderWidth) * kRenderHeight * 4);
  for (int i = 0; i < kRenderWidth * kRenderHeight; ++i) {
    bgra[i * 4 + 0] = app.rgb[i * 3 + 2];
    bgra[i * 4 + 1] = app.rgb[i * 3 + 1];
    bgra[i * 4 + 2] = app.rgb[i * 3 + 0];
    bgra[i * 4 + 3] = 255;
  }
  SetStretchBltMode(dc, HALFTONE);
  StretchDIBits(dc, 0, 0, w, h, 0, 0, kRenderWidth, kRenderHeight, bgra.data(), &g_bmi,
                DIB_RGB_COLORS, SRCCOPY);
}

// Screen-space brush cursor: colour = tool, dashed = the ray misses the surface.
void draw_cursor(HDC dc, HWND hwnd, const AppState& app) {
  RECT rc;
  GetClientRect(hwnd, &rc);
  const int cw = rc.right - rc.left, ch = rc.bottom - rc.top;
  if (cw <= 0 || ch <= 0) return;

  const double pixels_per_world =
      (kRenderHeight * 0.5) / (app.distance * std::tan(0.5 * 45.0 * 3.14159265358979 / 180.0));
  int r = static_cast<int>(app.brush_radius * pixels_per_world * (static_cast<double>(ch) / kRenderHeight));
  r = (std::max)(4, (std::min)(220, r));
  const int x = app.mouse_x * cw / kRenderWidth;
  const int y = app.mouse_y * ch / kRenderHeight;

  COLORREF color = RGB(120, 235, 150);
  if (app.tool == Tool::kCarve) color = RGB(245, 130, 120);
  if (!app.hover_hit) color = RGB(150, 160, 175);
  const int style = app.hover_hit ? PS_SOLID : PS_DOT;
  HPEN pen = CreatePen(style, 2, color);
  HGDIOBJ old_pen = SelectObject(dc, pen);
  HGDIOBJ old_brush = SelectObject(dc, GetStockObject(NULL_BRUSH));
  Ellipse(dc, x - r, y - r, x + r, y + r);
  // small cross in the middle so the exact stamp point is visible
  MoveToEx(dc, x - 4, y, nullptr);
  LineTo(dc, x + 4, y);
  MoveToEx(dc, x, y - 4, nullptr);
  LineTo(dc, x, y + 4);
  SelectObject(dc, old_brush);
  SelectObject(dc, old_pen);
  DeleteObject(pen);
}

void draw_hud(HDC dc, const AppState& app) {
  SetBkMode(dc, TRANSPARENT);
  char line[256];

  SetTextColor(dc, RGB(235, 240, 248));
  if (sculpt_active(app)) {
    std::snprintf(line, sizeof(line),
                  "SCULPT   %s   shape %s(3)   feel %s(4)   space %s(V) %s   r %.2f",
                  app.tool == Tool::kBuild ? "Build(1)" : "Carve(2)",
                  brush_shape_name(static_cast<BrushShape>(app.brush_shape)),
                  brush_style_name(static_cast<BrushStyle>(app.brush_style)),
                  brush_space_name(static_cast<BrushSpace>(app.brush_space)),
                  app.params.symmetry ? "SYM-X(M)" : "", app.brush_radius);
  } else {
    std::snprintf(line, sizeof(line), "ORBIT    (Tab = sculpt)   preset %d/6: %s", app.params.preset,
                  app.params.preset >= 1
                      ? preset_name(static_cast<Preset>(app.params.preset - 1))
                      : "custom");
  }
  TextOutA(dc, 10, 8, line, static_cast<int>(std::strlen(line)));

  std::snprintf(line, sizeof(line), "%.1f ms/frame   strokes %zu (add %zu / carve %zu)   segments %zu",
                app.last_frame_ms, app.params.strokes.size(), app.params.add_count(),
                app.params.carve_count(), app.params.segment_count());
  TextOutA(dc, 10, 26, line, static_cast<int>(std::strlen(line)));

  if (app.drawing) {
    std::snprintf(line, sizeof(line), "drawing: %zu points   %s",
                  app.builder.stroke().path.size(), ctrl_down() ? "INVERTED" : "");
    SetTextColor(dc, RGB(255, 214, 120));
    TextOutA(dc, 10, 44, line, static_cast<int>(std::strlen(line)));
  } else if (!app.last_action.empty() && now_seconds() - app.action_time < 4.0) {
    SetTextColor(dc, RGB(140, 235, 170));
    TextOutA(dc, 10, 44, app.last_action.c_str(), static_cast<int>(app.last_action.size()));
  }

  if (app.show_help) {
    SetTextColor(dc, RGB(200, 210, 225));
    const char* help[] = {
        "Tab: sculpt mode     LMB drag: paint     RMB/MMB drag: orbit     wheel: zoom",
        "1 Build 2 Carve 3 shape 4 feel V space M symmetry  Ctrl invert  [ ] size  Z undo",
        "arrows orbit   PgUp/PgDn zoom   E export   S save   O reload   H hide   Esc quit",
    };
    int y = kRenderHeight - 66;
    for (const char* h : help) { TextOutA(dc, 10, y, h, static_cast<int>(std::strlen(h))); y += 18; }
  }
}

// ---------------------------------------------------------------- sculpting helpers
bool hit_at(const AppState& app, int px, int py, Vec3* point, Vec3* normal) {
  const auto scene = current_scene(app);
  const Camera cam = current_camera(app);
  const Vec3 dir = camera_ray(cam, kRenderWidth, kRenderHeight, static_cast<float>(px),
                              static_cast<float>(py));
  float t = 0.0f;
  Vec3 n(0, 1, 0);
  if (!raycast(*scene, cam.eye, dir, 20.0f, &t, &n)) return false;
  if (point) *point = cam.eye + dir * t;
  if (normal) *normal = n;
  return true;
}

void update_hover(AppState& app) {
  Vec3 p, n;
  app.hover_hit = hit_at(app, app.mouse_x, app.mouse_y, &p, &n);
}

// Camera basis captured at stroke start: view-space brushes keep it for the whole stroke.
void camera_basis(const AppState& app, Vec3* right, Vec3* up, Vec3* forward) {
  const Camera cam = current_camera(app);
  *forward = normalize(cam.target - cam.eye);
  *right = normalize(cross(*forward, cam.up));
  *up = cross(*right, *forward);
}

void fill_brush_options(const AppState& app, StrokeBuildOptions* opts) {
  opts->shape = app.brush_shape;
  opts->style = app.brush_style;
  opts->space = app.brush_space;
  if (app.brush_space == static_cast<int>(BrushSpace::kView)) {
    camera_basis(app, &opts->view_u, &opts->view_v, &opts->view_w);
  }
}

void begin_stroke(AppState& app, int px, int py) {
  Vec3 p, n;
  if (!hit_at(app, px, py, &p, &n)) return;   // strokes must start on the surface
  StrokeBuildOptions opts;
  opts.kind = (app.tool == Tool::kCarve ? 1 : 0);
  if (ctrl_down()) opts.kind = 1 - opts.kind;
  fill_brush_options(app, &opts);
  opts.radius = app.brush_radius;
  opts.blend = app.brush_strength;
  app.builder.begin(p, n, opts);
  app.drawing = true;
  app.dirty = true;
}

void extend_stroke(AppState& app, int px, int py) {
  if (!app.drawing) return;
  Vec3 p, n;
  if (!hit_at(app, px, py, &p, &n)) return;   // dragging off the model pauses the stroke
  if (app.builder.add(p, n)) app.dirty = true;
}

void end_stroke(AppState& app) {
  if (!app.drawing) return;
  app.drawing = false;
  const Stroke committed = app.builder.finish();
  if (committed.path.empty()) return;
  push_undo(app);
  app.params.strokes.push_back(committed);
  std::size_t added = 1;
  if (app.params.symmetry != 0) {
    app.params.strokes.push_back(mirror_x(committed));
    added = 2;
  }
  char buf[200];
  std::snprintf(buf, sizeof(buf), "stroke committed: %zu points -> %zu object(s)%s (%zu strokes total)",
                committed.path.size(), added, app.params.symmetry ? ", mirrored" : "",
                app.params.strokes.size());
  set_action(app, buf);
  app.dirty = true;
}

// Deterministic synthetic stroke through the screen centre (used by the verification script
// and handy for demos): builds a 9-point arc across the surface under the crosshair.
void debug_stroke(AppState& app) {
  Vec3 p, n;
  if (!hit_at(app, kRenderWidth / 2, kRenderHeight / 2, &p, &n)) {
    set_action(app, "debug stroke: no surface under the crosshair");
    return;
  }
  const Vec3 forward = normalize(current_camera(app).target - current_camera(app).eye);
  Vec3 tangent = cross(n, forward);
  if (length(tangent) < 1e-4f) tangent = cross(n, Vec3(0, 1, 0));
  tangent = normalize(tangent);

  StrokeBuildOptions opts;
  opts.kind = (app.tool == Tool::kCarve ? 1 : 0);
  if (ctrl_down()) opts.kind = 1 - opts.kind;
  fill_brush_options(app, &opts);
  opts.radius = app.brush_radius;
  opts.blend = app.brush_strength;
  opts.spacing_factor = 0.30f;
  app.builder.begin(p, n, opts);
  for (int i = 1; i < 9; ++i) {
    const float t = (static_cast<float>(i) / 8.0f - 0.5f) * 0.55f;
    app.builder.add(p + tangent * t, n);
  }
  const Stroke s = app.builder.finish();
  push_undo(app);
  app.params.strokes.push_back(s);
  char buf[128];
  std::snprintf(buf, sizeof(buf), "debug stroke: 9 points, 1 object (total %zu strokes)",
                app.params.strokes.size());
  set_action(app, buf);
  app.dirty = true;
}

void undo(AppState& app) {
  if (app.undo.empty()) { set_action(app, "nothing to undo"); return; }
  app.redo.push_back(app.params);
  app.params = app.undo.back();
  app.undo.pop_back();
  set_action(app, "undo");
  app.dirty = true;
}

void redo(AppState& app) {
  if (app.redo.empty()) { set_action(app, "nothing to redo"); return; }
  app.undo.push_back(app.params);
  app.params = app.redo.back();
  app.redo.pop_back();
  set_action(app, "redo");
  app.dirty = true;
}

void on_key(AppState& app, WPARAM key) {
  SceneParams& p = app.params;
  const bool sculpt = sculpt_active(app);

  // digits are mode dependent: presets in ORBIT, brushes in SCULPT
  if (key >= '1' && key <= '6') {
    if (sculpt && key <= '4') {
      if (key == '1') {
        app.tool = Tool::kBuild;
        set_action(app, "brush: Build");
      } else if (key == '2') {
        app.tool = Tool::kCarve;
        set_action(app, "brush: Carve");
      } else if (key == '3') {
        app.brush_shape = (app.brush_shape + 1) % static_cast<int>(BrushShape::kCount);
        char b[96];
        std::snprintf(b, sizeof(b), "shape: %s",
                      brush_shape_name(static_cast<BrushShape>(app.brush_shape)));
        set_action(app, b);
      } else {
        app.brush_style = (app.brush_style + 1) % static_cast<int>(BrushStyle::kCount);
        char b[96];
        std::snprintf(b, sizeof(b), "feel: %s",
                      brush_style_name(static_cast<BrushStyle>(app.brush_style)));
        set_action(app, b);
      }
    } else if (!sculpt) {
      p.preset = static_cast<int>(key - '0');
      char buf[96];
      std::snprintf(buf, sizeof(buf), "preset %d/6: %s", p.preset,
                    preset_name(static_cast<Preset>(p.preset - 1)));
      set_action(app, buf);
    }
    app.dirty = true;
    return;
  }
  if (key == 'Y' && ctrl_down()) { redo(app); return; }

  switch (key) {
    case VK_TAB: app.mode = (app.mode == Mode::kSculpt) ? Mode::kOrbit : Mode::kSculpt;
      set_action(app, app.mode == Mode::kSculpt ? "sculpt mode" : "orbit mode"); break;
    case '0': p.preset = 0; set_action(app, "custom base"); break;
    case 'D': debug_stroke(app); return;
    case '[': app.brush_radius = (std::max)(0.04f, app.brush_radius - 0.02f); set_action(app, "radius -"); break;
    case ']': app.brush_radius = (std::min)(0.60f, app.brush_radius + 0.02f); set_action(app, "radius +"); break;
    case ',': app.brush_strength = (std::max)(0.005f, app.brush_strength - 0.01f); set_action(app, "strength -"); break;
    case '.': app.brush_strength = (std::min)(0.30f, app.brush_strength + 0.01f); set_action(app, "strength +"); break;
    case 'Z': undo(app); return;
    case 'X':
      if (!p.strokes.empty()) {
        push_undo(app);
        p.strokes.clear();
        set_action(app, "all strokes cleared");
      } else {
        set_action(app, "nothing to clear");
      }
      break;
    case 'B': p.mode = (p.mode + 1) % 4; set_action(app, "base mode changed"); break;
    case 'V':
      app.brush_space = (app.brush_space + 1) % static_cast<int>(BrushSpace::kCount);
      set_action(app, app.brush_space == static_cast<int>(BrushSpace::kView)
                          ? "brush space: view (screen-space / decal)"
                          : "brush space: surface (follows the normal)");
      break;
    case 'M':
      p.symmetry = p.symmetry ? 0 : 1;
      set_action(app, p.symmetry ? "symmetry X ON (every stroke is mirrored)" : "symmetry X OFF");
      break;
    case 'S': set_action(app, save_scene("scene.json", p) ? "saved scene.json" : "save FAILED"); break;
    case 'O': {
      SceneParams loaded;
      if (load_scene("scene.json", &loaded)) { p = loaded; set_action(app, "loaded scene.json"); }
      else set_action(app, "load FAILED");
      break;
    }
    case 'H': app.show_help = !app.show_help; break;
    case 'E': {
      const SceneParams eff = effective_params(app);
      const auto scene = build_scene(eff);
      const Mesh mesh = surface_nets(*scene, scene_bounds(eff), 96);
      const MeshStats stats = analyse(mesh);
      const bool ok = write_obj("out.obj", mesh) && write_stl("out.stl", mesh);
      char buf[256];
      std::snprintf(buf, sizeof(buf), "exported out.obj/out.stl  %zu tris, closed=%s, volume=%.3f",
                    mesh.triangle_count(), stats.closed ? "yes" : "NO", stats.volume);
      set_action(app, ok ? buf : "export FAILED");
      break;
    }
    case VK_LEFT: app.yaw += 0.12f; break;
    case VK_RIGHT: app.yaw -= 0.12f; break;
    case VK_UP: app.pitch = (std::min)(1.4f, app.pitch + 0.10f); break;
    case VK_DOWN: app.pitch = (std::max)(-1.4f, app.pitch - 0.10f); break;
    case VK_NEXT: app.distance = (std::max)(1.2f, app.distance - 0.25f); break;
    case VK_PRIOR: app.distance = (std::min)(8.0f, app.distance + 0.25f); break;
    case VK_ESCAPE: PostQuitMessage(0); return;
    default: break;
  }
  app.dirty = true;
}

LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  static POINT last{};
  static bool orbit_drag = false;

  auto to_render = [&](int x, int y) {
    RECT rc;
    GetClientRect(hwnd, &rc);
    const int cw = (std::max)(1, static_cast<int>(rc.right - rc.left));
    const int ch = (std::max)(1, static_cast<int>(rc.bottom - rc.top));
    return std::pair<int, int>(x * kRenderWidth / cw, y * kRenderHeight / ch);
  };

  switch (msg) {
    case WM_CREATE:
      g_app.rgb.assign(static_cast<std::size_t>(3) * kRenderWidth * kRenderHeight, 0);
      std::memset(&g_bmi, 0, sizeof(g_bmi));
      g_bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
      g_bmi.bmiHeader.biWidth = kRenderWidth;
      g_bmi.bmiHeader.biHeight = -kRenderHeight;
      g_bmi.bmiHeader.biPlanes = 1;
      g_bmi.bmiHeader.biBitCount = 32;
      g_bmi.bmiHeader.biCompression = BI_RGB;
      SetTimer(hwnd, 1, 16, nullptr);
      return 0;
    case WM_TIMER:
      if (g_app.dirty) { render_frame(g_app); InvalidateRect(hwnd, nullptr, FALSE); }
      return 0;
    case WM_PAINT: {
      PAINTSTRUCT ps;
      HDC dc = BeginPaint(hwnd, &ps);
      if (!g_app.rgb.empty()) blit(dc, hwnd, g_app);
      draw_hud(dc, g_app);
      draw_cursor(dc, hwnd, g_app);
      EndPaint(hwnd, &ps);
      return 0;
    }
    case WM_LBUTTONDOWN: {
      const int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
      const auto rp = to_render(x, y);
      g_app.mouse_x = rp.first;
      g_app.mouse_y = rp.second;
      if (sculpt_active(g_app)) {
        begin_stroke(g_app, rp.first, rp.second);
      } else {
        SetCapture(hwnd);
        orbit_drag = true;
        last.x = x;
        last.y = y;
      }
      return 0;
    }
    case WM_LBUTTONUP:
      if (g_app.drawing) end_stroke(g_app);
      if (orbit_drag) { ReleaseCapture(); orbit_drag = false; }
      return 0;
    case WM_RBUTTONDOWN:
    case WM_MBUTTONDOWN:
      SetCapture(hwnd);
      orbit_drag = true;
      last.x = GET_X_LPARAM(lp);
      last.y = GET_Y_LPARAM(lp);
      return 0;
    case WM_RBUTTONUP:
    case WM_MBUTTONUP:
      ReleaseCapture();
      orbit_drag = false;
      return 0;
    case WM_MOUSEMOVE: {
      const int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
      const auto rp = to_render(x, y);
      const bool moved = (rp.first != g_app.mouse_x || rp.second != g_app.mouse_y);
      g_app.mouse_x = rp.first;
      g_app.mouse_y = rp.second;

      if (g_app.drawing && (wp & MK_LBUTTON)) {
        extend_stroke(g_app, rp.first, rp.second);
        update_hover(g_app);
        return 0;
      }
      if (orbit_drag) {
        g_app.yaw -= (x - last.x) * 0.008f;
        g_app.pitch = (std::max)(-1.4f, (std::min)(1.4f, g_app.pitch + (y - last.y) * 0.008f));
        last.x = x;
        last.y = y;
        g_app.dirty = true;
        return 0;
      }
      if (moved) {
        update_hover(g_app);
        InvalidateRect(hwnd, nullptr, FALSE);   // cursor only; no re-render needed
        return 0;
      }
      return 0;
    }
    case WM_MOUSEWHEEL:
      g_app.distance =
          (std::max)(1.2f, (std::min)(8.0f, g_app.distance - GET_WHEEL_DELTA_WPARAM(wp) * 0.0015f));
      g_app.dirty = true;
      return 0;
    case WM_KEYDOWN:
      if (wp == VK_SPACE) { if (!g_app.space_held) { g_app.space_held = true; g_app.dirty = true; } return 0; }
      on_key(g_app, wp);
      return 0;
    case WM_KEYUP:
      if (wp == VK_SPACE) { g_app.space_held = false; g_app.dirty = true; return 0; }
      return 0;
    case WM_DESTROY:
      KillTimer(hwnd, 1);
      PostQuitMessage(0);
      return 0;
    default:
      return DefWindowProcA(hwnd, msg, wp, lp);
  }
}

}  // namespace

int main() {
  WNDCLASSEXA wc{};
  wc.cbSize = sizeof(wc);
  wc.style = CS_HREDRAW | CS_VREDRAW | CS_OWNDC;
  wc.lpfnWndProc = wnd_proc;
  wc.hInstance = GetModuleHandleA(nullptr);
  wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
  wc.lpszClassName = "PrintSDFViewer";
  if (!RegisterClassExA(&wc)) { std::fprintf(stderr, "RegisterClass failed\n"); return 1; }

  HWND hwnd = CreateWindowExA(0, wc.lpszClassName, "PrintSDF -- sculptable SDF viewer",
                              WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
                              kRenderWidth + 32, kRenderHeight + 96, nullptr, nullptr,
                              wc.hInstance, nullptr);
  if (!hwnd) { std::fprintf(stderr, "CreateWindow failed\n"); return 1; }
  ShowWindow(hwnd, SW_SHOW);
  UpdateWindow(hwnd);

  std::printf("PrintSDF viewer\n");
  std::printf("  Tab: sculpt mode   LMB drag: paint   RMB/MMB drag: orbit   wheel: zoom\n");
  std::printf("  1 Build  2 Carve  Ctrl invert  [ ] radius  , . strength\n");
  std::printf("  Z undo  Ctrl+Y redo  D debug stroke  1-6 presets (orbit mode)\n");
  std::printf("  E export  S save  O reload  H help  Esc quit\n");

  MSG msg;
  while (GetMessageA(&msg, nullptr, 0, 0) > 0) {
    TranslateMessage(&msg);
    DispatchMessageA(&msg);
  }
  return 0;
}
