#include "printsdf/mesh_field.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <limits>
#include <map>
#include <mutex>
#include <thread>

#include "printsdf/mesh.h"
#include "printsdf/mesh_io.h"

namespace printsdf {
namespace {

constexpr float kMaxDim = 1.15f;        // imports frame like the presets
constexpr int kMaxAxisSamples = 148;    // grid resolution along the longest dimension
constexpr float kLipschitz = 1.35f;     // safety factor for trilinear interpolation
constexpr int kLeafSize = 8;            // triangles per BVH leaf
constexpr std::size_t kMaxTriangles = 4u * 1024u * 1024u;  // refuse absurd inputs

struct Tri {
  Vec3 a, b, c;
  Vec3 n;
};
static float length2(const Vec3& v) { return dot(v, v); }

float point_tri_distance2(const Vec3& p, const Vec3& a, const Vec3& b, const Vec3& c) {
  const Vec3 ab = b - a, ac = c - a, ap = p - a;
  const float d1 = dot(ab, ap), d2 = dot(ac, ap);
  if (d1 <= 0 && d2 <= 0) return length2(ap);                       // vertex A
  const Vec3 bp = p - b;
  const float d3 = dot(ab, bp), d4 = dot(ac, bp);
  if (d3 >= 0 && d4 <= d3) return length2(bp);                      // vertex B
  const float vc = d1 * d4 - d3 * d2;
  if (vc <= 0 && d1 >= 0 && d3 <= 0)
    return length2(p - (a + ab * (d1 / (d1 - d3))));  // edge AB
  const Vec3 cp = p - c;
  const float d5 = dot(ab, cp), d6 = dot(ac, cp);
  if (d6 >= 0 && d5 <= d6) return length2(cp);                      // vertex C
  const float vb = d5 * d2 - d1 * d6;
  if (vb <= 0 && d2 >= 0 && d6 <= 0)
    return length2(p - (a + ac * (d2 / (d2 - d6))));  // edge AC
  const float va = d3 * d6 - d5 * d4;
  if (va <= 0 && (d4 - d3) >= 0 && (d5 - d6) >= 0) {                // edge BC
    const float t = (d4 - d3) / (d4 - d3 + d5 - d6);
    return length2(p - (b + (c - b) * t));
  }
  const float denom = 1 / (va + vb + vc);                           // face interior
  const Vec3 q = a + ab * (vb * denom) + ac * (vc * denom);
  return length2(p - q);
}

// Median-split BVH over triangle centroids, with pruned closest-point queries.
struct Bvh {
  struct Node {
    Aabb box{Vec3(0, 0, 0), Vec3(0, 0, 0)};
    int left = -1, right = -1;   // internal
    int first = 0, count = 0;    // leaf: slice into `order`
  };
  std::vector<Node> nodes;
  std::vector<int> order;

  void build(const std::vector<Tri>& tris) {
    order.resize(tris.size());
    for (std::size_t i = 0; i < tris.size(); ++i) order[i] = int(i);
    nodes.reserve(2 * tris.size() / kLeafSize + 4);
    build_range(tris, 0, int(tris.size()));
  }

  int build_range(const std::vector<Tri>& tris, int first, int last) {
    Node node;
    Aabb box = tri_box(tris[order[first]]);
    for (int i = first + 1; i < last; ++i) box.expand(tri_box(tris[order[i]]));
    node.box = box;
    node.first = first;
    node.count = last - first;
    const int index = int(nodes.size());
    nodes.push_back(node);
    if (node.count <= kLeafSize) return index;
    // Split at the median centroid along the box's longest axis.
    const Vec3 size = box.hi - box.lo;
    const int axis = size.x >= size.y && size.x >= size.z ? 0 : (size.y >= size.z ? 1 : 2);
    const int mid = first + node.count / 2;
    std::nth_element(order.begin() + first, order.begin() + mid, order.begin() + last,
                     [&](int l, int r) {
                       const Vec3 lc = centroid(tris[l]), rc = centroid(tris[r]);
                       return axis == 0 ? lc.x < rc.x : axis == 1 ? lc.y < rc.y : lc.z < rc.z;
                     });
    const int left = build_range(tris, first, mid);
    const int right = build_range(tris, mid, last);
    nodes[index].left = left;
    nodes[index].right = right;
    return index;
  }

  float closest2(const std::vector<Tri>& tris, const Vec3& p) const {
    float best = std::numeric_limits<float>::max();
    visit(tris, 0, p, best);
    return best;
  }

  // Number of triangles hit with a positive ray parameter (crossing parity for signs).
  int ray_crossings(const std::vector<Tri>& tris, const Vec3& o, const Vec3& d,
                    const Vec3& inv) const {
    int crossings = 0;
    ray_visit(tris, 0, o, d, inv, crossings);
    return crossings;
  }

  void ray_visit(const std::vector<Tri>& tris, int index, const Vec3& o, const Vec3& d,
                 const Vec3& inv, int& crossings) const {
    float t0, t1;
    if (!ray_box(o, inv, nodes[index].box, t0, t1) || t1 < 1e-6f) return;
    const Node& n = nodes[index];
    if (n.left < 0) {
      for (int i = 0; i < n.count; ++i) {
        const Tri& t = tris[order[n.first + i]];
        const Vec3 e1 = t.b - t.a, e2 = t.c - t.a;
        const Vec3 pv = cross(d, e2);
        const float det = dot(e1, pv);
        if (std::fabs(det) < 1e-12f) continue;
        const float k = 1 / det;
        const Vec3 tv = o - t.a;
        const float u = dot(tv, pv) * k;
        if (u <= 0 || u >= 1) continue;
        const Vec3 qv = cross(tv, e1);
        const float v = dot(d, qv) * k;
        if (v <= 0 || u + v >= 1) continue;
        if (dot(e2, qv) * k > 1e-6f) ++crossings;
      }
      return;
    }
    ray_visit(tris, n.left, o, d, inv, crossings);
    ray_visit(tris, n.right, o, d, inv, crossings);
  }

  static bool ray_box(const Vec3& o, const Vec3& inv, const Aabb& b, float& t0, float& t1) {
    float lo = -std::numeric_limits<float>::max(), hi = std::numeric_limits<float>::max();
    const float tx0 = (b.lo.x - o.x) * inv.x, tx1 = (b.hi.x - o.x) * inv.x;
    lo = (std::max)(lo, (std::min)(tx0, tx1));
    hi = (std::min)(hi, (std::max)(tx0, tx1));
    const float ty0 = (b.lo.y - o.y) * inv.y, ty1 = (b.hi.y - o.y) * inv.y;
    lo = (std::max)(lo, (std::min)(ty0, ty1));
    hi = (std::min)(hi, (std::max)(ty0, ty1));
    const float tz0 = (b.lo.z - o.z) * inv.z, tz1 = (b.hi.z - o.z) * inv.z;
    lo = (std::max)(lo, (std::min)(tz0, tz1));
    hi = (std::min)(hi, (std::max)(tz0, tz1));
    t0 = lo;
    t1 = hi;
    return hi >= (std::max)(lo, 0.f);
  }

  void visit(const std::vector<Tri>& tris, int index, const Vec3& p, float& best) const {
    const Node& n = nodes[index];
    const float dbox = dist2_box(p, n.box);
    if (dbox >= best) return;
    if (n.left < 0) {
      for (int i = 0; i < n.count; ++i) {
        const Tri& t = tris[order[n.first + i]];
        best = (std::min)(best, point_tri_distance2(p, t.a, t.b, t.c));
      }
      return;
    }
    visit(tris, n.left, p, best);
    visit(tris, n.right, p, best);
  }

  static Aabb tri_box(const Tri& t) {
    Aabb box{Vec3((std::min)(t.a.x, (std::min)(t.b.x, t.c.x)), (std::min)(t.a.y, (std::min)(t.b.y, t.c.y)),
                  (std::min)(t.a.z, (std::min)(t.b.z, t.c.z))),
             Vec3((std::max)(t.a.x, (std::max)(t.b.x, t.c.x)), (std::max)(t.a.y, (std::max)(t.b.y, t.c.y)),
                  (std::max)(t.a.z, (std::max)(t.b.z, t.c.z)))};
    return box;
  }
  static Vec3 centroid(const Tri& t) { return (t.a + t.b + t.c) * (1.f / 3.f); }
  static float dist2_box(const Vec3& p, const Aabb& b) {
    const float dx = (std::max)(std::max(b.lo.x - p.x, p.x - b.hi.x), 0.f);
    const float dy = (std::max)(std::max(b.lo.y - p.y, p.y - b.hi.y), 0.f);
    const float dz = (std::max)(std::max(b.lo.z - p.z, p.z - b.hi.z), 0.f);
    return dx * dx + dy * dy + dz * dz;
  }
};

class MeshField : public SdfNode {
 public:
  MeshField(std::string path, std::vector<float> samples, Vec3 grid_min, Vec3 grid_max,
            Vec3 cell, int nx, int ny, int nz, Aabb surface)
      : path_(std::move(path)), samples_(std::move(samples)), min_(grid_min), max_(grid_max),
        cell_(cell), nx_(nx), ny_(ny), nz_(nz), surface_(surface) {
    slack_ = std::sqrt(dot(cell_, cell_));  // full cell diagonal: keeps eval conservative
  }

  float eval(const Vec3& p) const override {
    // Conservative by construction: outside the grid the distance to the grid box is an
    // under-estimate of the distance to the surface it contains; inside, the interpolated
    // sample loses at most half a cell diagonal to bilinear smoothing, so we subtract it.
    const float dx = (std::max)(std::max(min_.x - p.x, p.x - max_.x), 0.f);
    const float dy = (std::max)(std::max(min_.y - p.y, p.y - max_.y), 0.f);
    const float dz = (std::max)(std::max(min_.z - p.z, p.z - max_.z), 0.f);
    const Vec3 q(std::clamp(p.x, min_.x, max_.x), std::clamp(p.y, min_.y, max_.y),
                 std::clamp(p.z, min_.z, max_.z));
    const Vec3 g((q.x - min_.x) / cell_.x, (q.y - min_.y) / cell_.y, (q.z - min_.z) / cell_.z);
    const int x = std::clamp(int(g.x), 0, nx_ - 2), y = std::clamp(int(g.y), 0, ny_ - 2),
              z = std::clamp(int(g.z), 0, nz_ - 2);
    const float fx = std::clamp(g.x - x, 0.f, 1.f), fy = std::clamp(g.y - y, 0.f, 1.f),
                fz = std::clamp(g.z - z, 0.f, 1.f);
    const auto at = [&](int i, int j, int k) { return samples_[(i * ny_ + j) * nz_ + k]; };
    const float v = (at(x, y, z) * (1 - fx) + at(x + 1, y, z) * fx) * (1 - fy) *
                        (1 - fz) +
                    (at(x, y + 1, z) * (1 - fx) + at(x + 1, y + 1, z) * fx) * fy * (1 - fz) +
                    (at(x, y, z + 1) * (1 - fx) + at(x + 1, y, z + 1) * fx) * (1 - fy) * fz +
                    (at(x, y + 1, z + 1) * (1 - fx) + at(x + 1, y + 1, z + 1) * fx) * fy * fz;
    const float inner = v - slack_;
    if (dx != 0 || dy != 0 || dz != 0) {
      const float edge = (std::max)(inner, 0.f);
      return std::sqrt(dx * dx + dy * dy + dz * dz + edge * edge);
    }
    return inner;
  }

  float lipschitz() const override { return kLipschitz; }
  Aabb aabb() const override { return surface_; }

  void write_json(std::ostream& os) const override {
    os << "{\"type\":\"import\",\"path\":\"" << path_ << "\",\"resolution\":[" << nx_ << ','
       << ny_ << ',' << nz_ << "]}";
  }

 private:
  std::string path_;
  std::vector<float> samples_;
  Vec3 min_, max_, cell_;
  int nx_, ny_, nz_;
  Aabb surface_;
  float slack_ = 0;
};

std::mutex& registry_mutex() {
  static std::mutex m;
  return m;
}

std::map<std::string, NodePtr>& registry() {
  static std::map<std::string, NodePtr> r;
  return r;
}

// Crossing-number sign test: parity of triangles pierced by a generic-direction ray.
// A generic direction (not axis aligned, strict u/v bounds) never lands on projected
// edges or vertices, which is what breaks naive axis-aligned parity on regular grids.
bool inside_mesh(const Bvh& bvh, const std::vector<Tri>& tris, const Vec3& p) {
  const Vec3 dir = normalize(Vec3(1.f, 3.7e-4f, 7.3e-4f));
  const Vec3 inv(1.f / dir.x, 1.f / dir.y, 1.f / dir.z);
  int crossings = bvh.ray_crossings(tris, p, dir, inv);
  return (crossings % 2) == 1;
}

}  // namespace

NodePtr registered_mesh_field(const std::string& path) {
  const std::lock_guard<std::mutex> lock(registry_mutex());
  const auto it = registry().find(path);
  return it == registry().end() ? nullptr : it->second;
}

void remember_mesh_field(const std::string& path, NodePtr field) {
  const std::lock_guard<std::mutex> lock(registry_mutex());
  registry()[path] = std::move(field);
}

NodePtr build_mesh_field(const std::string& path) {
  if (auto cached = registered_mesh_field(path)) return cached;
  Mesh mesh;
  if (!looks_like_stl(path) ? !read_obj(path, &mesh) : !read_stl_binary(path, &mesh))
    return nullptr;
  if (mesh.triangles.empty() || mesh.triangles.size() > kMaxTriangles) return nullptr;

  Aabb raw{mesh.positions.front(), mesh.positions.front()};
  for (const Vec3& v : mesh.positions) {
    raw.lo = Vec3((std::min)(raw.lo.x, v.x), (std::min)(raw.lo.y, v.y), (std::min)(raw.lo.z, v.z));
    raw.hi = Vec3((std::max)(raw.hi.x, v.x), (std::max)(raw.hi.y, v.y), (std::max)(raw.hi.z, v.z));
  }
  const Vec3 extent = raw.hi - raw.lo;
  const float max_extent = (std::max)((std::max)(extent.x, extent.y), extent.z);
  if (!(max_extent > 1e-8f)) return nullptr;
  const float scale = kMaxDim / max_extent;
  const Vec3 center = (raw.lo + raw.hi) * 0.5f;

  std::vector<Tri> tris(mesh.triangles.size());
  Aabb bounds{Vec3(std::numeric_limits<float>::max(), std::numeric_limits<float>::max(),
                   std::numeric_limits<float>::max()),
              Vec3(-std::numeric_limits<float>::max(), -std::numeric_limits<float>::max(),
                   -std::numeric_limits<float>::max())};
  for (std::size_t i = 0; i < mesh.triangles.size(); ++i) {
    const auto& t = mesh.triangles[i];
    Tri tri{mesh.positions[t[0]], mesh.positions[t[1]], mesh.positions[t[2]], Vec3(0, 0, 0)};
    tri.a = (tri.a - center) * scale;
    tri.b = (tri.b - center) * scale;
    tri.c = (tri.c - center) * scale;
    tri.n = normalize(cross(tri.b - tri.a, tri.c - tri.a));
    bounds.expand(Aabb(Vec3((std::min)(tri.a.x, (std::min)(tri.b.x, tri.c.x)),
                            (std::min)(tri.a.y, (std::min)(tri.b.y, tri.c.y)),
                            (std::min)(tri.a.z, (std::min)(tri.b.z, tri.c.z))),
                       Vec3((std::max)(tri.a.x, (std::max)(tri.b.x, tri.c.x)),
                            (std::max)(tri.a.y, (std::max)(tri.b.y, tri.c.y)),
                            (std::max)(tri.a.z, (std::max)(tri.b.z, tri.c.z)))));
    tris[i] = tri;
  }
  if (tris.empty()) return nullptr;
  Bvh bvh;
  bvh.build(tris);

  const float cell_size = kMaxDim / float(kMaxAxisSamples);
  const Vec3 cell(cell_size, cell_size, cell_size);
  const Vec3 pad = cell * 2.f;
  const Vec3 grid_min = bounds.lo - pad;
  const Vec3 grid_max = bounds.hi + pad;
  const auto axis_samples = [&](float axis) {
    return std::clamp(int(axis / cell_size) + 5, 4, kMaxAxisSamples + 4);
  };
  const int nx = axis_samples(grid_max.x - grid_min.x);
  const int ny = axis_samples(grid_max.y - grid_min.y);
  const int nz = axis_samples(grid_max.z - grid_min.z);

  std::vector<float> samples(std::size_t(nx) * ny * nz);
  const auto sample_row_band = [&](int z0, int z1) {
    for (int k = z0; k < z1; ++k) {
      for (int j = 0; j < ny; ++j) {
        for (int i = 0; i < nx; ++i) {
          const Vec3 p(grid_min.x + (i + 0.5f) * cell.x, grid_min.y + (j + 0.5f) * cell.y,
                       grid_min.z + (k + 0.5f) * cell.z);
          const float d = std::sqrt(bvh.closest2(tris, p));
          samples[(std::size_t(i) * ny + j) * nz + k] = inside_mesh(bvh, tris, p) ? -d : d;
        }
      }
    }
  };
  const int hw = int(std::max(1u, std::thread::hardware_concurrency()));
  const int lanes = std::min(hw, 8);
  std::vector<std::thread> pool;
  const int band = (nz + lanes - 1) / lanes;
  for (int lane = 0; lane < lanes; ++lane) {
    const int z0 = lane * band, z1 = std::min(nz, z0 + band);
    if (z0 >= z1) break;
    pool.emplace_back(sample_row_band, z0, z1);
  }
  for (auto& t : pool) t.join();

  if (const char* dump = std::getenv("PRINTSDF_FIELD_DUMP")) {  // DEBUG(evidence): raw grid
    std::ofstream out(dump, std::ios::binary);
    const int dims[3] = {nx, ny, nz};
    out.write(reinterpret_cast<const char*>(dims), sizeof dims);
    out.write(reinterpret_cast<const char*>(samples.data()),
              std::streamsize(samples.size() * sizeof(float)));
  }
  auto field = std::make_shared<MeshField>(path, std::move(samples), grid_min, grid_max, cell,
                                           nx, ny, nz, bounds);
  remember_mesh_field(path, field);
  return field;
}

}  // namespace printsdf
