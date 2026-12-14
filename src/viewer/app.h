#pragma once
#include "viewer/heat_hud.h"
#include "viewer/frame_scheduler.h"
#include <mutex>
namespace printsdf {
struct App {
  Window window;
  ViewerState state;
  std::filesystem::path folder = ".";
  float x = -1, y = -1;
  bool quit = false, dirty = true, redraw = false, hidden = false;
  int drag = 0;
  char confirmation = 0;
  std::string notice;
  std::mutex import_mutex;
  std::string import_request, pending_import;
  bool importing = false;
  uint64_t seq = 0;
  double fps = 0;
  Clock::time_point last = Clock::now();
  std::unique_ptr<Frame> shown;
  Scheduler queue;
  bool refine = false, native = false;
  Clock::time_point changed = Clock::now();
  void handle(SDL_Event e);
  void command(char key, bool ctrl);
  void press_toolbar(int index);
  void open_import_dialog();
  void pump();
  bool tick();
};
}  // namespace printsdf