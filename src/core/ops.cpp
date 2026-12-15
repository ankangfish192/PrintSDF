#include "printsdf/ops.h"

#include <algorithm>
#include <numeric>
#include <cmath>
#include <cstddef>
#include <utility>
#include <vector>

namespace printsdf {

namespace {
// Two children this close are treated as a tie: the distance is still exact, but ownership
// is cleared so downstream code does not report a material that is a coin flip.
constexpr float kAttributeTie = 1e-7f;

float max_lipschitz(const std::vector<NodePtr>& nodes) {
  float k = 1.0f;
  for (const auto& n : nodes) k = std::max(k, n->lipschitz());
  return k;
}
}  // namespace

Union::Union(std::vector<NodePtr> children) : children_(std::move(children)) {
  k_ = max_lipschitz(children_);
}

float Union::eval(const Vec3& p) const {
  float d = children_.front()->eval(p);
  for (std::size_t i = 1; i < children_.size(); ++i) d = std::min(d, children_[i]->eval(p));
  return d;
}

SdfSample Union::sample(const Vec3& p) const {
  SdfSample best = children_.front()->sample(p);
  for (std::size_t i = 1; i < children_.size(); ++i) {
    const SdfSample s = children_[i]->sample(p);
    if (s.distance < best.distance - kAttributeTie) {
      best = s;
    } else if (std::fabs(s.distance - best.distance) <= kAttributeTie) {
      if (s.material != best.material || s.source != best.source) {
        best.material = -1;
        best.source = -1;
      }
      best.distance = std::min(best.distance, s.distance);
    }
  }
  return best;
}

Aabb Union::aabb() const {
  Aabb box;
  for (const auto& c : children_) box.expand(c->aabb());
  return box;
}

void Union::write_json(std::ostream& os) const {
  os << "{\"type\":\"union\",\"children\":[";
  for (std::size_t i = 0; i < children_.size(); ++i) {
    if (i) os << ",";
    children_[i]->write_json(os);
  }
  os << "]}";
}

Intersection::Intersection(std::vector<NodePtr> children) : children_(std::move(children)) {
  k_ = max_lipschitz(children_);
}

float Intersection::eval(const Vec3& p) const {
  float d = children_.front()->eval(p);
  for (std::size_t i = 1; i < children_.size(); ++i) d = std::max(d, children_[i]->eval(p));
  return d;
}

SdfSample Intersection::sample(const Vec3& p) const {
  SdfSample best = children_.front()->sample(p);
  for (std::size_t i = 1; i < children_.size(); ++i) {
    const SdfSample s = children_[i]->sample(p);
    if (s.distance > best.distance + kAttributeTie) {
      best = s;
    } else if (std::fabs(s.distance - best.distance) <= kAttributeTie) {
      if (s.material != best.material || s.source != best.source) {
        best.material = -1;
        best.source = -1;
      }
      best.distance = std::max(best.distance, s.distance);
    }
  }
  return best;
}

Aabb Intersection::aabb() const {
  Aabb box = children_.front()->aabb();
  for (std::size_t i = 1; i < children_.size(); ++i) {
    const Aabb b = children_[i]->aabb();
    box = {vmax(box.lo, b.lo), vmin(box.hi, b.hi)};
  }
  return box;
}

void Intersection::write_json(std::ostream& os) const {
  os << "{\"type\":\"intersection\",\"children\":[";
  for (std::size_t i = 0; i < children_.size(); ++i) {
    if (i) os << ",";
    children_[i]->write_json(os);
  }
  os << "]}";
}

SdfSample Subtraction::sample(const Vec3& p) const {
  const SdfSample a = a_->sample(p);
  const SdfSample b = b_->sample(p);
  const float neg_b = -b.distance;
  SdfSample out;
  if (a.distance > neg_b - kAttributeTie) {
    out = a;  // the solid wins, or the two sides tie at the seam
  } else {
    out = b;  // a cut face belongs to the cutter
    out.distance = neg_b;
    if (b.material < 0) {
      out.material = a.material;
      out.source = a.source;
    }
  }
  out.distance = std::max(a.distance, neg_b);
  return out;
}

void Subtraction::write_json(std::ostream& os) const {
  os << "{\"type\":\"subtraction\",\"a\":";
  a_->write_json(os);
  os << ",\"b\":";
  b_->write_json(os);
  os << "}";
}

void Translate::write_json(std::ostream& os) const {
  os << "{\"type\":\"translate\",\"offset\":[" << offset_.x << "," << offset_.y << ","
     << offset_.z << "],\"child\":";
  child_->write_json(os);
  os << "}";
}

// Quadratic polynomial smooth minimum (Inigo Quilez). Always <= min(a, b), so the field
// stays conservative: sphere tracing may take slightly smaller steps but never overshoots.
float smooth_min(float a, float b, float k) {
  if (k <= 0.0f) return std::min(a, b);
  const float h = std::clamp(0.5f + 0.5f * (b - a) / k, 0.0f, 1.0f);
  return (b * (1.0f - h) + a * h) - k * h * (1.0f - h);
}

// smax(a, b, k) = -smin(-a, -b, k): a smooth maximum, still conservative for sphere tracing.
float smooth_max(float a, float b, float k) { return -smooth_min(-a, -b, k); }

float SmoothSubtraction::eval(const Vec3& p) const {
  return smooth_max(a_->eval(p), -b_->eval(p), k_);
}

SdfSample SmoothSubtraction::sample(const Vec3& p) const {
  const SdfSample a = a_->sample(p);
  const SdfSample b = b_->sample(p);
  const float neg_b = -b.distance;
  SdfSample out;
  if (a.distance >= neg_b) {
    out = a;
  } else {
    out = b;
    out.distance = neg_b;
    if (b.material < 0) {
      out.material = a.material;
      out.source = a.source;
    }
  }
  out.distance = smooth_max(a.distance, neg_b, k_);
  return out;
}

void SmoothSubtraction::write_json(std::ostream& os) const {
  os << "{\"type\":\"smooth_subtraction\",\"k\":" << k_ << ",\"a\":";
  a_->write_json(os);
  os << ",\"b\":";
  b_->write_json(os);
  os << "}";
}

float SmoothIntersection::eval(const Vec3& p) const {
  return smooth_max(a_->eval(p), b_->eval(p), k_);
}

Aabb SmoothIntersection::aabb() const {
  const Aabb a = a_->aabb();
  const Aabb b = b_->aabb();
  return {vmax(a.lo, b.lo), vmin(a.hi, b.hi)};
}

void SmoothIntersection::write_json(std::ostream& os) const {
  os << "{\"type\":\"smooth_intersection\",\"k\":" << k_ << ",\"a\":";
  a_->write_json(os);
  os << ",\"b\":";
  b_->write_json(os);
  os << "}";
}

float SmoothUnion::eval(const Vec3& p) const { return smooth_min(a_->eval(p), b_->eval(p), k_); }

SdfSample SmoothUnion::sample(const Vec3& p) const {
  const SdfSample a = a_->sample(p);
  const SdfSample b = b_->sample(p);
  SdfSample out = (a.distance <= b.distance) ? a : b;
  out.distance = smooth_min(a.distance, b.distance, k_);
  return out;
}

Aabb SmoothUnion::aabb() const {
  const float pad = 0.5f * k_;  // the blend can push the surface outwards by up to k/2
  Aabb box = a_->aabb();
  box.expand(b_->aabb());
  return box.expanded(pad);
}

void SmoothUnion::write_json(std::ostream& os) const {
  os << "{\"type\":\"smooth_union\",\"k\":" << k_ << ",\"a\":";
  a_->write_json(os);
  os << ",\"b\":";
  b_->write_json(os);
  os << "}";
}


Aabb Frame::aabb() const {
  const Aabb b = child_->aabb();
  Aabb out;
  bool first = true;
  for (int i = 0; i < 8; ++i) {
    const Vec3 local((i & 1) ? b.hi.x : b.lo.x, (i & 2) ? b.hi.y : b.lo.y,
                     (i & 4) ? b.hi.z : b.lo.z);
    const Vec3 world = origin_ + to_world(local);
    if (first) { out = {world, world}; first = false; }
    else out.expand(world);
  }
  return out;
}

void Frame::write_json(std::ostream& os) const {
  os << "{\"type\":\"frame\",\"origin\":[" << origin_.x << "," << origin_.y << "," << origin_.z
     << "],\"ex\":[" << ex_.x << "," << ex_.y << "," << ex_.z << "],\"ey\":[" << ey_.x << ","
     << ey_.y << "," << ey_.z << "],\"ez\":[" << ez_.x << "," << ez_.y << "," << ez_.z
     << "],\"child\":";
  child_->write_json(os);
  os << "}";
}

void Slab::write_json(std::ostream& os) const {
  os << "{\"type\":\"slab\",\"normal\":[" << n_.x << "," << n_.y << "," << n_.z
     << "],\"d0\":" << d0_ << ",\"d1\":" << d1_ << "}";
}

void Round::write_json(std::ostream& os) const {
  os << "{\"type\":\"round\",\"radius\":" << radius_ << ",\"child\":";
  child_->write_json(os);
  os << "}";
}

// Every profile has zero slope at t = 0: a sharp crest leaves two surface sheets in one voxel,
// which the dual-grid mesher cannot represent (it showed up as non-watertight meshes).
float Inflate::profile_weight(float t) const {
  if (t >= 1.0f) return 0.0f;
  const float a = 1.0f - t * t;
  switch (profile_) {
    case 1: return a * std::sqrt(a);      // dome: broad, rounded, C1 at both ends
    case 2: {                             // plateau: flat top, smoothstep skirt
      if (t <= 0.35f) return 1.0f;
      const float u = (t - 0.35f) / 0.65f;  // 0..1
      return 1.0f - u * u * (3.0f - 2.0f * u);
    }
    case 3: return a * a * a;             // spike: narrow, concentrated, still rounded
    default: return a * a;                // clay: medium rounded pile
  }
}

float Inflate::max_slope() const {
  switch (profile_) {
    case 1: return 2.0f;
    case 2: return 3.0f;
    case 3: return 2.0f;
    default: return 2.0f;
  }
}

float Inflate::eval(const Vec3& p) const {
  const float d = base_->eval(p);
  const float db = brush_->eval(p);
  return d - amount_ * profile_weight(std::fabs(db) / falloff_);
}

SdfSample Inflate::sample(const Vec3& p) const {
  SdfSample s = base_->sample(p);
  const float db = brush_->eval(p);
  // Must use the same radial profile as eval(); the linear view under-counts dome/plateau
  // bulges and makes sample() disagree with eval() by up to the full profile difference.
  const float w = profile_weight(std::fabs(db) / falloff_);
  s.distance -= amount_ * w;  // the brush is a tool, so its ids never reach the surface
  return s;
}

void Inflate::write_json(std::ostream& os) const {
  os << "{\"type\":\"inflate\",\"amount\":" << amount_ << ",\"falloff\":" << falloff_
     << ",\"profile\":" << profile_ << ",\"base\":";
  base_->write_json(os);
  os << ",\"brush\":";
  brush_->write_json(os);
  os << "}";
}

}  // namespace printsdf
