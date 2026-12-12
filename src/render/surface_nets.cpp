#include "printsdf/mesh.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <functional>
#include <map>
#include <numeric>
#include <unordered_map>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace printsdf {

namespace {

inline std::size_t gid(int res, int x, int y, int z) {
  return (static_cast<std::size_t>(z) * (res + 1) + y) * (res + 1) + x;
}

inline std::size_t cid(int res, int x, int y, int z) {
  return (static_cast<std::size_t>(z) * res + y) * res + x;
}

}  // namespace

Mesh surface_nets(const SdfNode& node, const Aabb& box, int resolution) {
  Mesh mesh;
  if (resolution < 4) return mesh;

  const int n = resolution + 1;
  const Vec3 lo = box.lo;
  const Vec3 hi = box.hi;
  const Vec3 step = (hi - lo) / static_cast<float>(resolution);

  std::vector<float> field(static_cast<std::size_t>(n) * n * n);
  for (int z = 0; z < n; ++z) {
    for (int y = 0; y < n; ++y) {
      for (int x = 0; x < n; ++x) {
        const Vec3 p(lo.x + x * step.x, lo.y + y * step.y, lo.z + z * step.z);
        field[gid(resolution, x, y, z)] = node.eval(p);
      }
    }
  }

  // One vertex per sign-changing cell, placed at the average of its edge crossings.
  std::vector<int> cell_vertex(static_cast<std::size_t>(resolution) * resolution * resolution, -1);
  std::unordered_map<std::size_t, int> corner_vertices;
  static const int corner[8][3] = {{0,0,0},{1,0,0},{1,1,0},{0,1,0},{0,0,1},{1,0,1},{1,1,1},{0,1,1}};
  static const int edge[12][2] = {{0,1},{1,2},{2,3},{3,0},{4,5},{5,6},{6,7},{7,4},{0,4},{1,5},{2,6},{3,7}};

  for (int z = 0; z < resolution; ++z) {
    for (int y = 0; y < resolution; ++y) {
      for (int x = 0; x < resolution; ++x) {
        float v[8];
        bool inside[8];
        int inside_count = 0;
        for (int c = 0; c < 8; ++c) {
          const int gx = x + corner[c][0], gy = y + corner[c][1], gz = z + corner[c][2];
          v[c] = field[gid(resolution, gx, gy, gz)];
          inside[c] = v[c] < 0.0f;
          inside_count += inside[c] ? 1 : 0;
        }
        if (inside_count == 0 || inside_count == 8) continue;

        // At a tangent grid corner all three crossings can coincide. Share that
        // exact endpoint across cells, without welding nearby distinct surfaces.
        if (inside_count == 7) {
          int c = 0;
          while (inside[c]) ++c;
          if (v[c] == 0.0f) {
            const int gx = x + corner[c][0], gy = y + corner[c][1], gz = z + corner[c][2];
            const auto entry = corner_vertices.emplace(gid(resolution, gx, gy, gz),
                                                       static_cast<int>(mesh.positions.size()));
            if (!entry.second) {
              cell_vertex[cid(resolution, x, y, z)] = entry.first->second;
              continue;
            }
          }
        }

        Vec3 sum(0, 0, 0);
        int crossings = 0;
        for (int e = 0; e < 12; ++e) {
          const int a = edge[e][0], b = edge[e][1];
          if (inside[a] == inside[b]) continue;
          const float t = v[a] / (v[a] - v[b]);
          const Vec3 pa(lo.x + (x + corner[a][0]) * step.x, lo.y + (y + corner[a][1]) * step.y,
                        lo.z + (z + corner[a][2]) * step.z);
          const Vec3 pb(lo.x + (x + corner[b][0]) * step.x, lo.y + (y + corner[b][1]) * step.y,
                        lo.z + (z + corner[b][2]) * step.z);
          sum += pa + (pb - pa) * t;
          ++crossings;
        }
        if (crossings == 0) continue;
        const Vec3 p = sum / static_cast<float>(crossings);
        cell_vertex[cid(resolution, x, y, z)] = static_cast<int>(mesh.positions.size());
        mesh.positions.push_back(p);
      }
    }
  }

  auto cell_at = [&](int x, int y, int z) { return cell_vertex[cid(resolution, x, y, z)]; };
  auto push_quad = [&](int a, int b, int c, int d, bool flip) {
    if (a < 0 || b < 0 || c < 0 || d < 0) return;
    // A quad incident on a shared endpoint may collapse to a triangle or an edge.
    if (a == c || b == d) return;
    if (a == b || b == c || c == d || d == a) {
      if (a != b && b != c) mesh.triangles.push_back({a, flip ? c : b, flip ? b : c});
      if (a != d && c != d) mesh.triangles.push_back({a, flip ? d : c, flip ? c : d});
      return;
    }
    if (flip) mesh.triangles.push_back({a, c, b}), mesh.triangles.push_back({a, d, c});
    else mesh.triangles.push_back({a, b, c}), mesh.triangles.push_back({a, c, d});
  };

  // One quad per sign-changing interior grid edge, connecting the four adjacent cells.
  for (int z = 0; z < resolution; ++z) {
    for (int y = 0; y < resolution; ++y) {
      for (int x = 0; x < resolution; ++x) {
        // edge along +x
        if (x + 1 < resolution && y > 0 && z > 0) {
          const float f0 = field[gid(resolution, x, y, z)];
          const float f1 = field[gid(resolution, x + 1, y, z)];
          if ((f0 < 0) != (f1 < 0)) {
            push_quad(cell_at(x, y - 1, z - 1), cell_at(x, y, z - 1), cell_at(x, y, z),
                      cell_at(x, y - 1, z), f0 >= 0);
          }
        }
        // edge along +y
        if (y + 1 < resolution && x > 0 && z > 0) {
          const float f0 = field[gid(resolution, x, y, z)];
          const float f1 = field[gid(resolution, x, y + 1, z)];
          if ((f0 < 0) != (f1 < 0)) {
            push_quad(cell_at(x - 1, y, z - 1), cell_at(x, y, z - 1), cell_at(x, y, z),
                      cell_at(x - 1, y, z), f0 < 0);
          }
        }
        // edge along +z
        if (z + 1 < resolution && x > 0 && y > 0) {
          const float f0 = field[gid(resolution, x, y, z)];
          const float f1 = field[gid(resolution, x, y, z + 1)];
          if ((f0 < 0) != (f1 < 0)) {
            push_quad(cell_at(x - 1, y - 1, z), cell_at(x, y - 1, z), cell_at(x, y, z),
                      cell_at(x - 1, y, z), f0 >= 0);
          }
        }
      }
    }
  }
  return mesh;
}

MeshStats analyse(const Mesh& mesh) {
  MeshStats stats;
  std::unordered_map<long long, int> edges;
  auto key = [](int a, int b) {
    if (a > b) std::swap(a, b);
    return static_cast<long long>(a) * 2000000LL + b;
  };
  for (const auto& t : mesh.triangles) {
    for (int i = 0; i < 3; ++i) edges[key(t[i], t[(i + 1) % 3])] += 1;
  }
  stats.undirected_edges = static_cast<int>(edges.size());
  for (const auto& kv : edges) {
    if (kv.second == 1) ++stats.boundary_edges;
    if (kv.second > 2) ++stats.nonmanifold_edges;
  }
  stats.closed = stats.boundary_edges == 0 && stats.nonmanifold_edges == 0;

  // Signed volume via the divergence theorem.
  double vol = 0.0;
  for (const auto& t : mesh.triangles) {
    const Vec3& a = mesh.positions[t[0]];
    const Vec3& b = mesh.positions[t[1]];
    const Vec3& c = mesh.positions[t[2]];
    vol += static_cast<double>(dot(a, cross(b, c))) / 6.0;
  }
  stats.volume = static_cast<float>(vol);

  // Connected components over vertices that actually belong to a triangle.
  // (surface nets also emits vertices in cells that never contribute a quad; counting those
  //  inflated the component count enormously -- caught by the six-preset check.)
  std::vector<int> parent(mesh.positions.size());
  std::iota(parent.begin(), parent.end(), 0);
  std::function<int(int)> find = [&](int x) { return parent[x] == x ? x : parent[x] = find(parent[x]); };
  std::vector<char> used(mesh.positions.size(), 0);
  for (const auto& t : mesh.triangles) {
    used[t[0]] = used[t[1]] = used[t[2]] = 1;
    parent[find(t[0])] = find(t[1]);
    parent[find(t[1])] = find(t[2]);
  }
  std::vector<char> root_seen(mesh.positions.size(), 0);
  int comps = 0;
  for (std::size_t i = 0; i < parent.size(); ++i) {
    if (!used[i]) continue;
    const int r = find(static_cast<int>(i));
    if (!root_seen[r]) { root_seen[r] = 1; ++comps; }
  }
  stats.components = comps;
  return stats;
}

bool write_obj(const std::string& path, const Mesh& mesh) {
  std::ofstream out(path);
  if (!out) return false;
  out << "# PrintSDF -- dual-grid (surface nets) export\n";
  for (const auto& p : mesh.positions) out << "v " << p.x << ' ' << p.y << ' ' << p.z << '\n';
  for (const auto& t : mesh.triangles)
    out << "f " << (t[0] + 1) << ' ' << (t[1] + 1) << ' ' << (t[2] + 1) << '\n';
  return static_cast<bool>(out);
}

bool write_stl(const std::string& path, const Mesh& mesh) {
  std::ofstream out(path, std::ios::binary);
  if (!out) return false;
  char header[80] = "PrintSDF binary STL";
  out.write(header, 80);
  const uint32_t count = static_cast<uint32_t>(mesh.triangles.size());
  out.write(reinterpret_cast<const char*>(&count), 4);
  for (const auto& t : mesh.triangles) {
    const Vec3& a = mesh.positions[t[0]];
    const Vec3& b = mesh.positions[t[1]];
    const Vec3& c = mesh.positions[t[2]];
    const Vec3 n = normalize(cross(b - a, c - a));
    const float data[12] = {n.x, n.y, n.z, a.x, a.y, a.z, b.x, b.y, b.z, c.x, c.y, c.z};
    out.write(reinterpret_cast<const char*>(data), sizeof(data));
    const uint16_t attr = 0;
    out.write(reinterpret_cast<const char*>(&attr), 2);
  }
  return static_cast<bool>(out);
}

}  // namespace printsdf
