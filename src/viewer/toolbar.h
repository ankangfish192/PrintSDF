#pragma once
#include <SDL3/SDL.h>
namespace printsdf {
struct ToolbarButton {
  char key;
  bool ctrl;
  const char* label;
};
int toolbar_count();
ToolbarButton toolbar_button(int index);
SDL_FRect toolbar_rect(int index);
int toolbar_hit(float x, float y);
}  // namespace printsdf
