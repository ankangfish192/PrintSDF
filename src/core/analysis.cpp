#include "printsdf/analysis.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace printsdf {
namespace {

constexpr float kPi = 3.14159265358979323846f;

struct MarchResult {
  bool exited = false;
  bool hit_max_steps = false;
  bool hit_max_distance = false;
  float distance = 0.0f;
  int steps = 0;
};

Vec3 safe_normalize(const Vec3& v, const Vec3& fallback) {
  const float l = length(v);
  return l > 1e-8f ? v / l : fallback;
}

// Newton projection onto f=0. The input is expected to be near the surface; clamping keeps a
// bad normal from flinging the point across the model.
Vec3 refine_to_surface(const SdfNode& node, const Vec3& p) {
  Vec3 q = p;
  for (int i = 0; i < 4; ++i) {
    const float f = node.eval(q);
    if (std::fabs(f) <= 1e-5f) break;
    const Vec3 g = node.grad(q);
    const float gl = length(g);
    if (gl < 1e-6f) break;
    const float step = std::min(std::fabs(f) / gl, 0.25f);
    q = q - g * ((f > 0.0f ? step : -step) / gl);
  }
  return q;
}

// March along a unit direction from a surface point until the first sign change. The field is
// assumed to be a conservative distance bound, so |f|/K never steps over a zero crossing.
MarchResult march_to_exit(const SdfNode& node, const Vec3& start, const Vec3& dir,
                          float max_distance, float epsilon, int max_steps) {
  MarchResult out;
  const float k = std::max(1.0f, node.lipschitz());
  float t = std::max(epsilon, 1e-4f);
  if (t >= max_distance) {
    out.hit_max_distance = true;
    return out;
  }

  float f = node.eval(start + dir * t);
  if (f >= 0.0f) {
    // The refined point is not inside along this direction; do not fabricate a chord.
    return out;
  }

  float prev_t = 0.0f;
  for (int i = 0; i < max_steps; ++i) {
    if (t >= max_distance) {
      out.hit_max_distance = true;
      return out;
    }
    const float step = std::max(-f / k, 1e-4f);
    prev_t = t;
    t = std::min(t + step, max_distance);
    f = node.eval(start + dir * t);
    ++out.steps;

    if (f < 0.0f) continue;

    // Bisect the last inside / first outside bracket.
    float lo = prev_t;
    float hi = t;
    for (int b = 0; b < 16; ++b) {
      const float mid = 0.5f * (lo + hi);
      const float fm = node.eval(start + dir * mid);
      if (fm < 0.0f) {
        lo = mid;
      } else {
        hi = mid;
      }
    }
    out.exited = true;
    out.distance = hi;
    return out;
  }

  out.hit_max_steps = true;
  return out;
}

// 2*max|f| is the group brief's medial estimate. The adaptive exit march can step over the
// crease where the field reaches its maximum, so sample the whole chord and refine the peak.
float max_abs_on_ray(const SdfNode& node, const Vec3& start, const Vec3& dir, float distance) {
  if (distance <= 0.0f) return 0.0f;
  const int samples = 24;
  float best_t = 0.0f;
  float best = 0.0f;
  for (int i = 0; i <= samples; ++i) {
    const float t = distance * static_cast<float>(i) / static_cast<float>(samples);
    const float v = -node.eval(start + dir * t);
    if (v > best) {
      best = v;
      best_t = t;
    }
  }

  const float step = distance / static_cast<float>(samples);
  float lo = std::max(0.0f, best_t - step);
  float hi = std::min(distance, best_t + step);
  for (int i = 0; i < 10; ++i) {
    const float m1 = lo + (hi - lo) / 3.0f;
    const float m2 = hi - (hi - lo) / 3.0f;
    const float v1 = -node.eval(start + dir * m1);
    const float v2 = -node.eval(start + dir * m2);
    if (v1 < v2) {
      lo = m1;
    } else {
      hi = m2;
    }
  }
  const float t = 0.5f * (lo + hi);
  return std::max(best, -node.eval(start + dir * t));
}

}  // namespace

SurfaceAttributes analyse_surface(const SdfNode& node, const Vec3& p,
                                  const AnalysisOptions& options) {
  SurfaceAttributes out;
  out.position = refine_to_surface(node, p);
  out.distance = node.eval(out.position);

  const Vec3 g = node.grad(out.position);
  out.normal = safe_normalize(g, Vec3(0.0f, 1.0f, 0.0f));

  const SdfSample sample = node.sample(out.position);
  out.material = sample.material;
  out.source = sample.source;

  const int directions = std::max(1, std::min(options.thickness_directions, 9));
  const float epsilon = std::max(options.surface_epsilon, 1e-4f);
  const float max_distance = std::max(options.max_thickness, epsilon * 20.0f);
  const int max_steps = std::max(options.max_steps, 8);
  const Vec3 inward = -out.normal;

  const MarchResult normal_march =
      march_to_exit(node, out.position, inward, max_distance, epsilon, max_steps);
  out.thickness.normal_resolved = normal_march.exited;
  out.thickness.normal_exit = normal_march.exited ? normal_march.distance : 0.0f;
  const float normal_span = normal_march.exited ? normal_march.distance : max_distance;
  out.local_feature_radius = max_abs_on_ray(node, out.position, inward, normal_span);
  out.thickness.medial_2f = 2.0f * out.local_feature_radius;

  int tested = 1;
  int resolved = normal_march.exited ? 1 : 0;
  float min_exit = normal_march.exited ? normal_march.distance : std::numeric_limits<float>::max();
  bool any_max_steps = normal_march.hit_max_steps;

  if (directions > 1) {
    // An orthonormal basis around the outward normal; the extra rays tilt away from -n.
    Vec3 tangent;
    if (std::fabs(out.normal.y) < 0.9f) {
      tangent = safe_normalize(cross(out.normal, Vec3(0.0f, 1.0f, 0.0f)), Vec3(1.0f, 0.0f, 0.0f));
    } else {
      tangent = safe_normalize(cross(out.normal, Vec3(1.0f, 0.0f, 0.0f)), Vec3(0.0f, 0.0f, 1.0f));
    }
    const Vec3 bitangent = safe_normalize(cross(out.normal, tangent), Vec3(0.0f, 0.0f, 1.0f));
    const float tilt_deg = std::max(1.0f, std::min(options.tilt_deg, 80.0f));
    const float tilt = tilt_deg * kPi / 180.0f;
    const int extra = directions - 1;
    for (int i = 0; i < extra; ++i) {
      const float azimuth = 2.0f * kPi * static_cast<float>(i) / static_cast<float>(extra);
      const Vec3 dir = safe_normalize(
          inward * std::cos(tilt) +
              (tangent * std::cos(azimuth) + bitangent * std::sin(azimuth)) * std::sin(tilt),
          inward);
      const MarchResult m =
          march_to_exit(node, out.position, dir, max_distance, epsilon, max_steps);
      ++tested;
      if (m.exited) {
        ++resolved;
        min_exit = std::min(min_exit, m.distance);
      }
      any_max_steps = any_max_steps || m.hit_max_steps;
    }
  }

  out.thickness.tested = tested;
  out.thickness.resolved = resolved;
  out.thickness.coverage = static_cast<float>(resolved) / static_cast<float>(tested);
  out.thickness.min_exit = resolved > 0 ? min_exit : 0.0f;
  if (resolved == tested) {
    out.thickness.status = ProbeStatus::kOk;
  } else if (resolved > 0) {
    out.thickness.status = ProbeStatus::kAmbiguous;
  } else {
    out.thickness.status = any_max_steps ? ProbeStatus::kMaxSteps : ProbeStatus::kNoExit;
  }

  Vec3 build = normalize(options.build_direction);
  if (length(build) < 0.5f) build = Vec3(0.0f, 1.0f, 0.0f);
  const float cosine = std::max(-1.0f, std::min(1.0f, dot(out.normal, build)));
  out.overhang_deg = std::acos(cosine) * 180.0f / kPi;
  out.overhang_candidate = out.overhang_deg > 90.0f + options.overhang_threshold_deg;
  return out;
}

const char* probe_status_name(ProbeStatus status) {
  switch (status) {
    case ProbeStatus::kOk:
      return "ok";
    case ProbeStatus::kAmbiguous:
      return "ambiguous";
    case ProbeStatus::kNoExit:
      return "no-exit";
    case ProbeStatus::kMaxSteps:
      return "max-steps";
  }
  return "unknown";
}

}  // namespace printsdf
