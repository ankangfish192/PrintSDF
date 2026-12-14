#pragma once
#include "printsdf/stroke_builder.h"
#include "render/cpu_renderer.h"
#include <filesystem>
#include <mutex>
#include <string>

namespace printsdf {
constexpr int canvas_w = 1280, canvas_h = 720;
struct ViewerState {
  SceneParams params;
  HeatOptions heat;
  StrokeBuildOptions brush;
  StrokeBuilder builder;
  float yaw = 0.9f, pitch = 0.38f, distance = 2.2f;
  bool sculpt = false, space = false, help = false;
  std::vector<SceneParams> undo, redo;
  bool editing() const { return sculpt || space; }
  Camera camera() const { return orbit_camera(yaw, pitch, distance); }
  SceneParams effective() const;
  bool pick(float x, float y, Vec3& p, Vec3& n) const;
  bool paint(float x, float y, bool invert);
  void finish();
  void cancel() {
    builder.cancel();
    space = false;
  }
  void key(char key, bool ctrl = false);
  bool save(const std::filesystem::path& dir, bool overwrite) const;
  bool load(const std::filesystem::path& dir);
  bool import_model(const std::string& path);
  bool export_mesh(const std::filesystem::path& dir, bool overwrite) const;

 private:
  void remember();
};
}  // namespace printsdf
