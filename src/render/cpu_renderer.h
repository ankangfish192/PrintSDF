#pragma once

#include <string>
#include <atomic>
#include "render/surface_probe.h"

#include "printsdf/sdf.h"

namespace printsdf {

struct Camera {
  Vec3 eye{2.1f, 1.35f, 2.1f};
  Vec3 target{0.0f, 0.0f, 0.0f};
  Vec3 up{0.0f, 1.0f, 0.0f};
  float fov_degrees = 45.0f;
};

struct RenderSettings {
  int width = 640;
  int height = 480;
  int max_steps = 160;
  float epsilon = 1e-3f;
  float max_distance = 20.0f;
  HeatOptions heat;
  const Aabb* bounds = nullptr;  // Optional padded, conservative bounds for primary rays.
  bool preview = false;
  Sample* samples = nullptr;  // Optional output: width * height, same lifetime as rgb.
  const std::atomic<bool>* cancel = nullptr;
};

struct RenderStats {
  long long rays = 0;
  long long field_evaluations = 0;
  long long misses = 0;
  long long risks = 0, unknown = 0;
};

// Sphere-traces the field into an 8-bit RGB buffer (row-major, top row first).
void render_cpu(const SdfNode& node, const Camera& camera, const RenderSettings& settings,
                unsigned char* rgb, RenderStats* stats);

// Same, split into horizontal bands across worker threads (interactive preview).
void render_cpu_threaded(const SdfNode& node, const Camera& camera, const RenderSettings& settings,
                         unsigned char* rgb, RenderStats* stats, int threads);

bool write_ppm(const std::string& path, int width, int height, const unsigned char* rgb);

// Ray through a pixel (origin in the top-left corner, x to the right, y downwards).
Vec3 camera_ray(const Camera& camera, int width, int height, float px, float py);

// Sphere-trace a single ray; returns true and sets *t_hit and *normal on a hit. The optional
// material/source outputs record which tagged object owns the hit surface.
bool raycast(const SdfNode& node, const Vec3& origin, const Vec3& dir, float max_distance,
             float* t_hit, Vec3* normal, int* material = nullptr, int* source = nullptr);

// Orbit camera helper used by the viewer.
Camera orbit_camera(float yaw_radians, float pitch_radians, float distance);

}  // namespace printsdf
