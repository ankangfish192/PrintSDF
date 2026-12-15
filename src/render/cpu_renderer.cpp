#include "render/cpu_renderer.h"
#include "render/heat_palette.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <thread>
#include <vector>
#include <string>

namespace printsdf {

namespace {

bool intersects(const Aabb& b, Vec3 origin, Vec3 dir) {
  float first = 0, last = std::numeric_limits<float>::infinity();
  auto slab = [&](float lo, float hi, float pos, float d) {
    if (d == 0) return pos >= lo && pos <= hi;
    float a = (lo - pos) / d, z = (hi - pos) / d;
    if (a > z) std::swap(a, z);
    first = std::max(first, a);
    last = std::min(last, z);
    return first <= last;
  };
  return slab(b.lo.x, b.hi.x, origin.x, dir.x) && slab(b.lo.y, b.hi.y, origin.y, dir.y) &&
         slab(b.lo.z, b.hi.z, origin.z, dir.z);
}

bool trace(const SdfNode& node, const Vec3& origin, const Vec3& dir, const RenderSettings& s,
           float* t_hit, long long* evals) {
  if (s.bounds && !intersects(*s.bounds, origin, dir)) return false;
  const float k = node.lipschitz();
  float t = 0.0f;
  for (int i = 0; i < s.max_steps; ++i) {
    const Vec3 p = origin + dir * t;
    const float d = node.eval(p);
    if (evals) ++(*evals);
    if (d < s.epsilon) { *t_hit = t; return true; }
    t += std::max(d / k, s.epsilon * 0.5f);
    if (t > s.max_distance) break;
  }
  return false;
}

Vec3 background(const Vec3& dir) {
  const float t = std::clamp(0.5f * (dir.y + 1.0f), 0.0f, 1.0f);
  return lerp(Vec3(0.10f, 0.12f, 0.16f), Vec3(0.55f, 0.62f, 0.72f), t);
}

void render_band(const SdfNode& node, const Camera& camera, const RenderSettings& settings,
                 unsigned char* rgb, RenderStats* stats, int y0, int y1) {
  const Vec3 forward = normalize(camera.target - camera.eye);
  const Vec3 right = normalize(cross(forward, camera.up));
  const Vec3 up = cross(right, forward);
  const float aspect = static_cast<float>(settings.width) / static_cast<float>(settings.height);
  const float half_height = std::tan(0.5f * camera.fov_degrees * 3.14159265358979f / 180.0f);
  const Vec3 light = normalize(Vec3(0.5f, 0.9f, 0.45f));

  long long local_evals = 0, local_misses = 0;
  for (int y = y0; y < y1; ++y) {
    if (settings.cancel && settings.cancel->load(std::memory_order_relaxed)) break;
    for (int x = 0; x < settings.width; ++x) {
      const float u = (2.0f * (x + 0.5f) / settings.width - 1.0f) * aspect * half_height;
      const float v = (1.0f - 2.0f * (y + 0.5f) / settings.height) * half_height;
      const Vec3 dir = normalize(forward + right * u + up * v);

      float t = 0.0f;
      Vec3 color = background(dir);
      Sample sample;
      if (trace(node, camera.eye, dir, settings, &t, &local_evals)) {
        const Vec3 p = camera.eye + dir * t;
        const Vec3 n = node.normal(p);
        const float diffuse = std::max(0.0f, dot(n, light));
        if (settings.heat.mode != Mode::Normal) {
          sample = probe(node, p, n, settings.heat, settings.preview);
          color = palette(sample, settings.heat) * (0.72f + 0.28f * diffuse);
          if (stats) {
            stats->unknown += !sample.known();
            stats->risks += risky(sample, settings.heat);
          }
        } else {
          sample.status = Quality::Valid;
          const float rim = std::pow(1.0f - std::max(0.0f, dot(n, -dir)), 3.0f);
          const float up_bias = 0.5f + 0.5f * n.y;  // fake sky occlusion
          const Vec3 albedo(0.82f, 0.45f, 0.34f);
          color = albedo * (0.12f + 0.75f * diffuse * up_bias) + Vec3(0.25f, 0.35f, 0.5f) * rim * 0.4f;
          color = color * std::clamp(1.0f - 0.05f * t, 0.55f, 1.0f);
        }
      } else {
        ++local_misses;
      }
      if (settings.samples) settings.samples[y * settings.width + x] = sample;
      const int idx = 3 * (y * settings.width + x);
      rgb[idx + 0] = static_cast<unsigned char>(std::clamp(color.x, 0.0f, 1.0f) * 255.0f + 0.5f);
      rgb[idx + 1] = static_cast<unsigned char>(std::clamp(color.y, 0.0f, 1.0f) * 255.0f + 0.5f);
      rgb[idx + 2] = static_cast<unsigned char>(std::clamp(color.z, 0.0f, 1.0f) * 255.0f + 0.5f);
    }
  }
  if (stats) {
    stats->field_evaluations += local_evals;
    stats->misses += local_misses;
  }
}

}  // namespace

void render_cpu(const SdfNode& node, const Camera& camera, const RenderSettings& settings,
                unsigned char* rgb, RenderStats* stats) {
  render_cpu_threaded(node, camera, settings, rgb, stats, 1);
}

void render_cpu_threaded(const SdfNode& node, const Camera& camera, const RenderSettings& settings,
                         unsigned char* rgb, RenderStats* stats, int threads) {
  if (stats) *stats = RenderStats{};
  const int workers = std::max(1, std::min(threads, settings.height));
  if (workers == 1) {
    if (stats) stats->rays = static_cast<long long>(settings.width) * settings.height;
    render_band(node, camera, settings, rgb, stats, 0, settings.height);
    return;
  }
  std::vector<std::thread> pool;
  std::vector<RenderStats> partial(workers);
  std::atomic<int> row{0};
  auto work = [&](int i) {
    while (!settings.cancel || !settings.cancel->load(std::memory_order_relaxed)) {
      const int y = row.fetch_add(4);
      if (y >= settings.height) break;
      render_band(node, camera, settings, rgb, &partial[i], y, std::min(y + 4, settings.height));
    }
  };
  try {
    for (int i = 1; i < workers; ++i) pool.emplace_back(work, i);
  } catch (...) {
    for (auto& t : pool) t.join();
    throw;
  }
  work(0);
  for (auto& t : pool) t.join();
  if (stats) {
    stats->rays = static_cast<long long>(settings.width) * settings.height;
    for (auto& s : partial) {
      stats->misses += s.misses;
      stats->field_evaluations += s.field_evaluations;
      stats->unknown += s.unknown;
      stats->risks += s.risks;
    }
  }
}

bool write_ppm(const std::string& path, int width, int height, const unsigned char* rgb) {
  std::ofstream out(path, std::ios::binary);
  if (!out) return false;
  out << "P6\n" << width << " " << height << "\n255\n";
  out.write(reinterpret_cast<const char*>(rgb), static_cast<std::streamsize>(3) * width * height);
  return static_cast<bool>(out);
}

Vec3 camera_ray(const Camera& camera, int width, int height, float px, float py) {
  const Vec3 forward = normalize(camera.target - camera.eye);
  const Vec3 right = normalize(cross(forward, camera.up));
  const Vec3 up = cross(right, forward);
  const float aspect = static_cast<float>(width) / static_cast<float>(height);
  const float half_height = std::tan(0.5f * camera.fov_degrees * 3.14159265358979f / 180.0f);
  const float u = (2.0f * px / width - 1.0f) * aspect * half_height;
  const float v = (1.0f - 2.0f * py / height) * half_height;
  return normalize(forward + right * u + up * v);
}

bool raycast(const SdfNode& node, const Vec3& origin, const Vec3& dir, float max_distance,
             float* t_hit, Vec3* normal, int* material, int* source) {
  RenderSettings rs;
  rs.max_distance = max_distance;
  float t = 0.0f;
  if (!trace(node, origin, dir, rs, &t, nullptr)) return false;
  const Vec3 p = origin + dir * t;
  if (t_hit) *t_hit = t;
  if (normal) *normal = node.normal(p);
  if (material || source) {
    const SdfSample s = node.sample(p);
    if (material) *material = s.material;
    if (source) *source = s.source;
  }
  return true;
}

Camera orbit_camera(float yaw, float pitch, float distance) {
  Camera cam;
  cam.eye = Vec3(distance * std::cos(pitch) * std::cos(yaw), distance * std::sin(pitch),
                 distance * std::cos(pitch) * std::sin(yaw));
  return cam;
}

}  // namespace printsdf
