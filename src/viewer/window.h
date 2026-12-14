#pragma once
#include <SDL3/SDL.h>
#include <string>
#include <vector>

namespace printsdf {

void require_sdl(bool ok);
struct Window {
  SDL_Window* window = nullptr;
  SDL_Renderer* renderer = nullptr;
  SDL_Texture* texture = nullptr;
  int width = 0, height = 0;
  Window() = default;
  Window(const Window&) = delete;
  Window& operator=(const Window&) = delete;
  void open();
  void upload(const std::vector<unsigned char>& rgb, int w, int h);
  void present(const std::string& capture = {});
  ~Window();
};
}  // namespace printsdf
