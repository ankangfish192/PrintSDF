#include "viewer/replay.h"
#include <SDL3/SDL_main.h>
#include <cstdio>
#include <exception>
using namespace printsdf;
int main(int argc, char** argv) try {
  App app;
  app.window.open();
  app.state.key('1');
  if (argc == 2 && std::string(argv[1]) == "--smoke") {
    while (!app.tick()) {
      app.pump();
      if (app.quit) return 1;
      SDL_Delay(1);
    }
    return 0;
  }
  if (argc == 5 && std::string(argv[1]) == "--replay" && std::string(argv[2]) == "acceptance" &&
      std::string(argv[3]) == "--output") {
    acceptance(app, argv[4]);
    return 0;
  }
  if (argc == 4 && std::string(argv[1]) == "--benchmark" && std::string(argv[2]) == "--output") {
    benchmark(app, argv[3]);
    return 0;
  }
  if (argc != 1) return 2;
  while (!app.quit) {
    app.pump();
    if (!app.tick()) SDL_Delay(2);
  }
  return 0;
} catch (const std::exception& ex) {
  std::fprintf(stderr, "%s\n", ex.what());
  return 1;
}
