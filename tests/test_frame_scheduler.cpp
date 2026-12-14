#include "check_viewer.h"
#include "viewer/frame_scheduler.h"
using namespace printsdf;
int main() {
  ViewerState s;
  s.key('4');
  s.key('t');
  Scheduler q;
  uint64_t version = 0, seen = 0;
  int previews = 0;
  auto next = [&]() {
    auto start = Clock::now();
    for (;;) {
      if (auto f = q.take()) return f;
      CHECK(ms(start) < 5000);
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
  };
  q.submit({s, ++version}, false);
  auto first = next();
  CHECK(!first->preview);
  q.submit({s, ++version}, false);
  std::this_thread::sleep_for(std::chrono::milliseconds(2));
  auto begin = Clock::now();
  while (ms(begin) < 800) {
    s.yaw += .001f;
    q.submit({s, ++version}, true);
    if (auto f = q.take()) {
      CHECK(f->preview && f->view.version > seen);
      seen = f->view.version;
      ++previews;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(3));
  }
  CHECK(previews > 1);
  s.key('t');
  q.submit({s, ++version}, false);
  auto f = next();
  CHECK(!f->preview && f->view.version == version && f->view.heat.mode == Mode::Overhang);
  q.submit({s, ++version}, false);
}