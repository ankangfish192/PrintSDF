#include "viewer/window.h"
#include "viewer/viewer_state.h"
#include <cstdio>
#include <stdexcept>

namespace printsdf {
void require_sdl(bool ok) {
  if (!ok) throw std::runtime_error(SDL_GetError());
}
void Window::open() {
  require_sdl(SDL_Init(SDL_INIT_VIDEO));
  require_sdl(SDL_CreateWindowAndRenderer("PrintSDF  /  Surface inspection", canvas_w, canvas_h,
      SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY, &window, &renderer));
  require_sdl(SDL_SetRenderLogicalPresentation(renderer, canvas_w, canvas_h,
                                              SDL_LOGICAL_PRESENTATION_LETTERBOX));
  std::printf("video=%s renderer=%s\n", SDL_GetCurrentVideoDriver(), SDL_GetRendererName(renderer));
}
void Window::upload(const std::vector<unsigned char>& rgb, int w, int h) {
  if (w <= 0 || h <= 0 || rgb.size() != std::size_t(w) * h * 3) throw std::runtime_error("Bad RGB frame");
  if (width != w || height != h) {
    if (texture) SDL_DestroyTexture(texture);
    texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGB24, SDL_TEXTUREACCESS_STREAMING, w, h);
    require_sdl(texture != nullptr);
    width = w;
    height = h;
  }
  require_sdl(SDL_UpdateTexture(texture, nullptr, rgb.data(), w * 3));
  require_sdl(SDL_SetRenderDrawColor(renderer, 12, 18, 25, 255));
  require_sdl(SDL_RenderClear(renderer));
  require_sdl(SDL_RenderTexture(renderer, texture, nullptr, nullptr));
}
void Window::present(const std::string& capture) {
  if (!capture.empty()) {
    auto* pixels = SDL_RenderReadPixels(renderer, nullptr);
    require_sdl(pixels != nullptr);
    const bool saved = SDL_SaveBMP(pixels, capture.c_str());
    SDL_DestroySurface(pixels);
    require_sdl(saved);
  }
  require_sdl(SDL_RenderPresent(renderer));
}
Window::~Window() {
  if (texture) SDL_DestroyTexture(texture);
  if (renderer) SDL_DestroyRenderer(renderer);
  if (window) SDL_DestroyWindow(window);
  SDL_Quit();
}
}  // namespace printsdf
