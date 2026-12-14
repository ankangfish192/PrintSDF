#include "check_viewer.h"
#include "viewer/viewer_state.h"
#include <filesystem>
using namespace printsdf;
int main() {
  ViewerState s;
  s.key('1');
  s.key('m');
  s.key('\t');
  Vec3 p, n;
  CHECK(!s.pick(-1, 0, p, n));
  CHECK(s.pick(640, 360, p, n) && std::abs(length(p) - 0.6f) < 0.002f);
  CHECK(!s.paint(0, 0, false));
  auto before = scene_to_json(s.params);
  CHECK(s.paint(640, 360, true) && s.builder.stroke().kind == 1);
  s.cancel();
  s.key('t');
  s.key('-');
  s.key('-');
  CHECK(s.heat.thin == .04f);
  s.key('t');
  s.key('=');
  CHECK(s.heat.angle == 50);
  s.key('n');
  CHECK(scene_to_json(s.params) == before);
  CHECK(s.paint(640, 360, false));
  CHECK(s.paint(692, 360, false));
  CHECK(s.effective().strokes.size() == 2 && scene_to_json(s.params) == before);
  auto preview = scene_to_json(s.effective());
  s.finish();
  CHECK(scene_to_json(s.params) == preview);
  s.key('z');
  CHECK(scene_to_json(s.params) == before);
  s.key('y', true);
  CHECK(scene_to_json(s.params) == preview);
  s.key('2');
  CHECK(s.paint(640, 360, false));
  s.cancel();
  CHECK(scene_to_json(s.params) == preview);
  auto dir = std::filesystem::current_path() / "test-viewer-io";
  std::filesystem::create_directories(dir);
  CHECK(s.save(dir, true));
  CHECK(!s.save(dir, false));
  s.key('x');
  CHECK(s.load(dir));
  CHECK(scene_to_json(s.params) == preview);
  CHECK(!s.load(dir / "missing"));
  CHECK(scene_to_json(s.params) == preview);
  CHECK(s.export_mesh(dir, true));
  CHECK(!s.export_mesh(dir, false));
  CHECK(std::filesystem::file_size(dir / "out.stl") > 84 &&
        std::filesystem::file_size(dir / "out.obj") > 0);
}
