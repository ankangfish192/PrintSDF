#include "printsdf/primitives.h"

#include <algorithm>
#include <cmath>

namespace printsdf {

Aabb Sphere::aabb() const {
  const Vec3 r(radius_, radius_, radius_);
  return {-r, r};
}

void Sphere::write_json(std::ostream& os) const {
  os << "{\"type\":\"sphere\",\"radius\":" << radius_ << "}";
}

Aabb Box::aabb() const { return {-half_, half_}; }

void Box::write_json(std::ostream& os) const {
  os << "{\"type\":\"box\",\"half\":[" << half_.x << "," << half_.y << "," << half_.z << "]}";
}

float Box::eval(const Vec3& p) const {
  const Vec3 q = vabs(p) - half_;
  const Vec3 outside = vmax(q, Vec3(0.0f, 0.0f, 0.0f));
  return length(outside) + std::min(max_component(q), 0.0f);
}

Vec3 Box::grad(const Vec3& p) const {
  const Vec3 q = vabs(p) - half_;
  if (q.x > 0.0f || q.y > 0.0f || q.z > 0.0f) {
    const Vec3 outside = vmax(q, Vec3(0.0f, 0.0f, 0.0f));
    const float len = length(outside);
    if (len > 0.0f) {
      const Vec3 n = outside / len;
      return {n.x * (p.x < 0 ? -1.0f : 1.0f), n.y * (p.y < 0 ? -1.0f : 1.0f),
              n.z * (p.z < 0 ? -1.0f : 1.0f)};
    }
  }
  if (q.x >= q.y && q.x >= q.z) return {p.x < 0 ? -1.0f : 1.0f, 0.0f, 0.0f};
  if (q.y >= q.z) return {0.0f, p.y < 0 ? -1.0f : 1.0f, 0.0f};
  return {0.0f, 0.0f, p.z < 0 ? -1.0f : 1.0f};
}

Aabb Plane::aabb() const {
  const float inf = 1e9f;
  return {Vec3(-inf, -inf, -inf), Vec3(inf, inf, inf)};
}

void Plane::write_json(std::ostream& os) const {
  os << "{\"type\":\"plane\",\"normal\":[" << n_.x << "," << n_.y << "," << n_.z
     << "],\"offset\":" << offset_ << "}";
}

float Capsule::eval(const Vec3& p) const {
  const Vec3 pa = p - a_;
  const Vec3 ba = b_ - a_;
  const float len2 = dot(ba, ba);
  if (len2 < 1e-12f) return length(pa) - radius_;
  const float h = std::clamp(dot(pa, ba) / len2, 0.0f, 1.0f);
  return length(pa - ba * h) - radius_;
}

Vec3 Capsule::grad(const Vec3& p) const {
  const Vec3 pa = p - a_;
  const Vec3 ba = b_ - a_;
  const float len2 = dot(ba, ba);
  const float h = len2 < 1e-12f ? 0.0f : std::clamp(dot(pa, ba) / len2, 0.0f, 1.0f);
  return normalize(pa - ba * h);
}

Aabb Capsule::aabb() const {
  const Vec3 r(radius_, radius_, radius_);
  return {vmin(a_, b_) - r, vmax(a_, b_) + r};
}

void Capsule::write_json(std::ostream& os) const {
  os << "{\"type\":\"capsule\",\"a\":[" << a_.x << "," << a_.y << "," << a_.z << "],\"b\":["
     << b_.x << "," << b_.y << "," << b_.z << "],\"radius\":" << radius_ << "}";
}


float Cylinder::eval_axis_y(const Vec3& p) const {
  const float dx = std::sqrt(p.x * p.x + p.z * p.z) - radius_;
  const float dy = std::fabs(p.y) - half_height_;
  const float ox = (std::max)(dx, 0.0f);
  const float oy = (std::max)(dy, 0.0f);
  return (std::min)((std::max)(dx, dy), 0.0f) + std::sqrt(ox * ox + oy * oy);
}

Vec3 Cylinder::grad(const Vec3& p) const {
  const float radial_len = std::sqrt(p.x * p.x + p.z * p.z);
  const Vec3 radial = radial_len > 1e-6f ? Vec3(p.x / radial_len, 0.0f, p.z / radial_len)
                                         : Vec3(1.0f, 0.0f, 0.0f);
  const float dr = radial_len - radius_;
  const float dy = std::fabs(p.y) - half_height_;
  const Vec3 vertical(0.0f, p.y < 0.0f ? -1.0f : 1.0f, 0.0f);
  if (dr > 0.0f && dy > 0.0f) return normalize(radial * dr + vertical * dy);
  if (dr >= dy) return radial;
  return vertical;
}

Aabb Cylinder::aabb() const {
  return {Vec3(-radius_, -half_height_, -radius_), Vec3(radius_, half_height_, radius_)};
}

void Cylinder::write_json(std::ostream& os) const {
  os << "{\"type\":\"cylinder\",\"radius\":" << radius_ << ",\"half_height\":" << half_height_ << "}";
}

float RoundCone::eval(const Vec3& p) const {
  const Vec3 ba = b_ - a_;
  const float l2 = dot(ba, ba);
  if (l2 < 1e-12f) return length(p - a_) - (std::max)(radius_a_, radius_b_);
  const float rr = radius_a_ - radius_b_;
  const float a2 = l2 - rr * rr;
  const float il2 = 1.0f / l2;
  const Vec3 pa = p - a_;
  const float y = dot(pa, ba);
  const float z = y - l2;
  const Vec3 xv = pa * l2 - ba * y;
  const float x2 = dot(xv, xv);
  const float y2 = y * y * l2;
  const float z2 = z * z * l2;
  const float k = (rr < 0.0f ? -1.0f : 1.0f) * rr * rr * x2;
  if ((z < 0.0f ? -1.0f : 1.0f) * a2 * z2 > k) return std::sqrt(x2 + z2) * il2 - radius_b_;
  if ((y < 0.0f ? -1.0f : 1.0f) * a2 * y2 < k) return std::sqrt(x2 + y2) * il2 - radius_a_;
  return (std::sqrt(x2 * a2 * il2) + y * rr) * il2 - radius_a_;
}

Aabb RoundCone::aabb() const {
  const float r = (std::max)(radius_a_, radius_b_);
  const Vec3 pad(r, r, r);
  return {vmin(a_, b_) - pad, vmax(a_, b_) + pad};
}

void RoundCone::write_json(std::ostream& os) const {
  os << "{\"type\":\"round_cone\",\"a\":[" << a_.x << "," << a_.y << "," << a_.z << "],\"b\":["
     << b_.x << "," << b_.y << "," << b_.z << "],\"radius_a\":" << radius_a_
     << ",\"radius_b\":" << radius_b_ << "}";
}

}  // namespace printsdf
