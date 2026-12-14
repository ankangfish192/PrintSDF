#include "viewer/toolbar.h"
namespace printsdf {
namespace {
constexpr float kPad = 14, kGap = 6, kHeight = 28, kLeft = 16;
constexpr float kRowY[2] = {602, 636};
constexpr int kPerRow = 9;  // presets + view controls, then actions
// Glyph advance of the debug font is 8 px and the HUD draws it at 1.5x scale.
constexpr float kCharW = 12;
struct Def {
  const char* label;
  char key;
  bool ctrl;
};
constexpr Def kButtons[] = {
    {"1 SPHERE", '1', false}, {"2 BOX", '2', false},   {"3 DUMB", '3', false},
    {"4 CUP", '4', false},    {"5 SHELL", '5', false}, {"6 BRIDGE", '6', false},
    {"T MAP", 't', false},    {"THIN -", '-', false},  {"THIN +", '=', false},
    {"SCULPT", '\t', false},  {"MIRROR", 'm', false},  {"UNDO", 'z', false},
    {"REDO", 'y', true},      {"SAVE", 's', false},    {"LOAD", 'o', false},
    {"EXPORT", 'e', false},   {"IMPORT", 'i', false},  {"HELP", 'h', false},
};
float label_w(const char* s) {
  float w = 0;
  for (; *s; ++s) w += kCharW;
  return w;
}
}  // namespace
int toolbar_count() { return int(sizeof kButtons / sizeof kButtons[0]); }
ToolbarButton toolbar_button(int index) {
  const auto& d = kButtons[index];
  return {d.key, d.ctrl, d.label};
}
SDL_FRect toolbar_rect(int index) {
  const int row = index < kPerRow ? 0 : 1;
  float x = kLeft;
  for (int j = row ? kPerRow : 0; j < index; ++j) x += label_w(kButtons[j].label) + kPad + kGap;
  return {x, kRowY[row], label_w(kButtons[index].label) + kPad, kHeight};
}
int toolbar_hit(float x, float y) {
  for (int i = 0; i < toolbar_count(); ++i) {
    const auto r = toolbar_rect(i);
    if (x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h) return i;
  }
  return -1;
}
}  // namespace printsdf
