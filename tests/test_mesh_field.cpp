#include "printsdf/mesh_field.h"

#include <cmath>
#include <filesystem>
#include <cstdio>
#include <vector>

#include "printsdf/mesh.h"
#include "printsdf/scene.h"
#include "render/cpu_renderer.h"

using namespace printsdf;

namespace {
int failures = 0;
void check(bool ok, const char* what) {
  if (!ok) {
    std::printf("FAIL %s\n", what);
    ++failures;
  }
}

Mesh unit_cube() {  // closed, outward-wound, edge length 2 around the origin
  Mesh mesh;
  mesh.positions = {
      Vec3(-1, -1, -1), Vec3(1, -1, -1), Vec3(1, 1, -1),  Vec3(-1, 1, -1),
      Vec3(-1, -1, 1),  Vec3(1, -1, 1),  Vec3(1, 1, 1),   Vec3(-1, 1, 1),
  };
  const int faces[][3] = {{0, 3, 2}, {0, 2, 1}, {4, 5, 6}, {4, 6, 7},
                          {0, 1, 5}, {0, 5, 4}, {2, 3, 7}, {2, 7, 6},
                          {1, 2, 6}, {1, 6, 5}, {3, 0, 4}, {3, 4, 7}};
  for (const auto& f : faces) mesh.triangles.push_back({f[0], f[1], f[2]});
  return mesh;
}
}  // namespace

int main() {
  namespace fs = std::filesystem;
  const fs::path dir = fs::temp_directory_path() / "printsdf-mesh-field-test";
  fs::create_directories(dir);
  const std::string obj = (dir / "cube.obj").string();
  const std::string stl = (dir / "cube.stl").string();
  check(write_obj(obj, unit_cube()), "write cube obj");
  check(write_stl(stl, unit_cube()), "write cube stl");

  auto field = build_mesh_field(obj);
  check(field != nullptr, "obj converts");
  auto again = build_mesh_field(obj);
  check(again == field, "conversion is cached");
  auto stl_field = build_mesh_field(stl);
  check(stl_field != nullptr, "stl converts");

  // The cube is normalized to longest dimension 1.15, so its half extent is 0.575.
  const float half = 1.15f / 2;
  check(field->eval(Vec3(0, 0, 0)) < 0, "center is inside");
  check(field->eval(Vec3(half, 0, 0)) < 0, "face interior is inside");
  check(field->eval(Vec3(2, 0, 0)) > 0, "far outside is positive");
  check(field->eval(Vec3(half + 0.3f, 0, 0)) > 0, "just outside is positive");
  const float face = field->eval(Vec3(half - 0.2f, 0, 0));
  check(std::fabs(face + 0.2f) < 0.08f, "plane face distance is metric");
  check(field->lipschitz() >= 1.f, "lipschitz covers interpolation");
  const Aabb box = field->aabb();
  check(box.lo.y > -0.62f && box.hi.y < 0.62f, "aabb matches normalization");
  check(field->eval(box.lo - Vec3(1, 1, 1)) > 0, "outside-grid eval is positive");

  // Raycasting an imported sphere must not false-hit the padded voxel grid bounding box.
  const auto sphere = build_preset(Preset::kSphere);
  const std::string sphere_obj = (dir / "sphere.obj").string();
  check(write_obj(sphere_obj, surface_nets(*sphere, sphere->aabb().expanded(0.15f), 48)),
        "write sphere obj");
  auto sphere_field = build_mesh_field(sphere_obj);
  check(sphere_field != nullptr, "sphere obj converts");
  float t_hit = 0.f;
  Vec3 hit_n;
  check(!raycast(*sphere_field, Vec3(0.50f, 0.50f, 2.0f), Vec3(0.f, 0.f, -1.f), 20.f, &t_hit, &hit_n),
        "ray piercing empty grid corner misses imported sphere");
  check(raycast(*sphere_field, Vec3(0.f, 0.f, 2.0f), Vec3(0.f, 0.f, -1.f), 20.f, &t_hit, &hit_n) &&
            std::fabs(t_hit - (2.0f - half)) < 0.05f,
        "center ray hits imported sphere surface instead of grid box");

  // Scene round trip: import survives JSON and rebuilds from the registry.
  SceneParams params;
  params.import_path = obj;
  const auto scene = build_scene(params);
  check(scene->eval(Vec3(0, 0, 0)) < 0, "scene evaluates imported base");
  const std::string json = scene_to_json(params);
  check(json.find("\"import\"") != std::string::npos, "json carries the import");
  SceneParams loaded;
  check(scene_from_json(json, &loaded) && loaded.import_path == obj, "json restores the import");
  check(loaded.import_path == params.import_path, "round trip identical");
  check(std::fabs(build_scene(loaded)->eval(Vec3(0, 0, 0)) - scene->eval(Vec3(0, 0, 0))) < 1e-4f,
        "restored scene matches");

  SceneParams preset;
  preset.preset = 4;  // switching presets drops the import
  check(preset.import_path.empty(), "preset scenes carry no import");

  check(build_mesh_field((dir / "missing.obj").string()) == nullptr, "missing file fails cleanly");
  std::remove(obj.c_str());
  std::remove(stl.c_str());
  std::remove(sphere_obj.c_str());
  fs::remove_all(dir);

  if (failures) {
    std::printf("%d failures\n", failures);
    return 1;
  }
  std::printf("mesh_field checks passed\n");
  return 0;
}
