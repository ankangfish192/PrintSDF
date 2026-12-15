#include "printsdf/report.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace printsdf {

namespace {

long long edge_key(int a, int b) {
  if (a > b) std::swap(a, b);
  return static_cast<long long>(a) * 2000000LL + b;
}

// Count connected rings among boundary edges: each ring is one hole in the surface.
int count_boundary_loops(const Mesh& mesh) {
  std::unordered_map<long long, int> edge_count;
  for (const auto& t : mesh.triangles) {
    for (int i = 0; i < 3; ++i) edge_count[edge_key(t[i], t[(i + 1) % 3])] += 1;
  }
  std::unordered_map<int, std::vector<int>> adj;
  for (const auto& kv : edge_count) {
    if (kv.second != 1) continue;
    const int a = static_cast<int>(kv.first / 2000000LL);
    const int b = static_cast<int>(kv.first % 2000000LL);
    adj[a].push_back(b);
    adj[b].push_back(a);
  }
  std::unordered_set<int> visited;
  int loops = 0;
  for (const auto& kv : adj) {
    if (visited.count(kv.first)) continue;
    ++loops;
    std::vector<int> stack{kv.first};
    visited.insert(kv.first);
    while (!stack.empty()) {
      const int v = stack.back();
      stack.pop_back();
      for (int n : adj[v]) {
        if (!visited.count(n)) {
          visited.insert(n);
          stack.push_back(n);
        }
      }
    }
  }
  return loops;
}

Aabb compute_bounds(const Mesh& mesh) {
  Aabb b;
  if (mesh.positions.empty()) return b;
  b.lo = b.hi = mesh.positions[0];
  for (const auto& p : mesh.positions) {
    b.lo.x = std::min(b.lo.x, p.x);
    b.lo.y = std::min(b.lo.y, p.y);
    b.lo.z = std::min(b.lo.z, p.z);
    b.hi.x = std::max(b.hi.x, p.x);
    b.hi.y = std::max(b.hi.y, p.y);
    b.hi.z = std::max(b.hi.z, p.z);
  }
  return b;
}

float compute_surface_area(const Mesh& mesh) {
  double area = 0.0;
  for (const auto& t : mesh.triangles) {
    const Vec3& a = mesh.positions[t[0]];
    const Vec3& b = mesh.positions[t[1]];
    const Vec3& c = mesh.positions[t[2]];
    area += 0.5 * static_cast<double>(length(cross(b - a, c - a)));
  }
  return static_cast<float>(area);
}

}  // namespace

MeshReport make_mesh_report(const Mesh& mesh) {
  MeshReport r;
  r.vertices = mesh.vertex_count();
  r.triangles = mesh.triangle_count();
  r.bounds = compute_bounds(mesh);
  r.surface_area = compute_surface_area(mesh);

  const MeshStats s = analyse(mesh);
  r.undirected_edges = s.undirected_edges;
  r.boundary_edges = s.boundary_edges;
  r.nonmanifold_edges = s.nonmanifold_edges;
  r.components = s.components;
  r.volume = s.volume;
  r.closed = s.closed;
  r.boundary_loops = count_boundary_loops(mesh);
  r.orientation_ok = r.volume >= 0.0f;
  r.watertight = r.closed && r.orientation_ok;

  if (r.vertices == 0) {
    // An empty mesh has no boundary edges and volume 0, so the closed / outward predicates
    // would be satisfied vacuously. It is never export-ready.
    r.closed = false;
    r.watertight = false;
    r.issues.push_back("empty mesh (no vertices)");
  } else {
    if (r.boundary_edges > 0) {
      char buf[128];
      std::snprintf(buf, sizeof(buf),
                    "open boundary: %d edges in %d hole loop(s)", r.boundary_edges,
                    r.boundary_loops);
      r.issues.push_back(buf);
    }
    if (r.nonmanifold_edges > 0) {
      char buf[128];
      std::snprintf(buf, sizeof(buf), "non-manifold edges: %d", r.nonmanifold_edges);
      r.issues.push_back(buf);
    }
    if (!r.orientation_ok) r.issues.push_back("inward orientation (negative signed volume)");
    if (r.components == 0) r.issues.push_back("no connected components");
  }
  return r;
}

std::string mesh_report_to_text(const MeshReport& r) {
  std::ostringstream os;
  os << "PrintSDF mesh report\n";
  os << "vertices        : " << r.vertices << '\n';
  os << "triangles       : " << r.triangles << '\n';
  os << "edges           : " << r.undirected_edges << '\n';
  os << "boundary edges  : " << r.boundary_edges << "  (" << r.boundary_loops
     << " hole loop(s))\n";
  os << "non-manifold    : " << r.nonmanifold_edges << '\n';
  os << "components      : " << r.components << '\n';
  os << "volume          : " << r.volume << '\n';
  os << "surface area    : " << r.surface_area << '\n';
  os << "bounds          : [" << r.bounds.lo.x << ", " << r.bounds.lo.y << ", " << r.bounds.lo.z
     << "] -> [" << r.bounds.hi.x << ", " << r.bounds.hi.y << ", " << r.bounds.hi.z << "]\n";
  os << "closed          : " << (r.closed ? "yes" : "NO") << '\n';
  os << "orientation     : " << (r.orientation_ok ? "outward" : "INWARD") << '\n';
  os << "export-ready    : " << (r.exportable() ? "yes" : "NO") << '\n';
  if (!r.issues.empty()) {
    os << "issues:\n";
    for (const auto& s : r.issues) os << "  - " << s << '\n';
  }
  return os.str();
}

std::string mesh_report_to_json(const MeshReport& r) {
  std::ostringstream os;
  os.precision(9);
  os << "{\n";
  os << "  \"vertices\": " << r.vertices << ",\n";
  os << "  \"triangles\": " << r.triangles << ",\n";
  os << "  \"undirected_edges\": " << r.undirected_edges << ",\n";
  os << "  \"boundary_edges\": " << r.boundary_edges << ",\n";
  os << "  \"boundary_loops\": " << r.boundary_loops << ",\n";
  os << "  \"nonmanifold_edges\": " << r.nonmanifold_edges << ",\n";
  os << "  \"components\": " << r.components << ",\n";
  os << "  \"volume\": " << r.volume << ",\n";
  os << "  \"surface_area\": " << r.surface_area << ",\n";
  os << "  \"bounds\": {\"lo\": [" << r.bounds.lo.x << ", " << r.bounds.lo.y << ", "
     << r.bounds.lo.z << "], \"hi\": [" << r.bounds.hi.x << ", " << r.bounds.hi.y << ", "
     << r.bounds.hi.z << "]},\n";
  os << "  \"closed\": " << (r.closed ? "true" : "false") << ",\n";
  os << "  \"orientation_ok\": " << (r.orientation_ok ? "true" : "false") << ",\n";
  os << "  \"watertight\": " << (r.watertight ? "true" : "false") << ",\n";
  os << "  \"exportable\": " << (r.exportable() ? "true" : "false") << ",\n";
  os << "  \"issues\": [";
  for (std::size_t i = 0; i < r.issues.size(); ++i) {
    if (i) os << ", ";
    os << '"';
    for (char c : r.issues[i]) {
      if (c == '"' || c == '\\') os << '\\';
      os << c;
    }
    os << '"';
  }
  os << "]\n}\n";
  return os.str();
}

bool write_mesh_report(const std::string& prefix, const MeshReport& report) {
  // Create parent directory if the prefix contains a path separator.
  const auto slash = prefix.find_last_of("/\\");
  if (slash != std::string::npos) {
    const std::string dir = prefix.substr(0, slash);
    std::string mkdir_cmd = "mkdir \"" + dir + "\" 2>nul";
    // On POSIX shells this is a no-op fallback; the heatmap writer already uses the same
    // convention, so callers on Windows get the directory made by the earlier bundle write.
    (void)std::system(mkdir_cmd.c_str());
  }
  std::ofstream txt(prefix + "_report.txt");
  if (!txt) return false;
  txt << mesh_report_to_text(report);
  const bool ok_txt = static_cast<bool>(txt);
  txt.close();

  std::ofstream json(prefix + "_report.json");
  if (!json) return false;
  json << mesh_report_to_json(report);
  return ok_txt && static_cast<bool>(json);
}

}  // namespace printsdf
