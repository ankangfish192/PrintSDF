#include "printsdf/mesh_io.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>
#include <tuple>
#include <utility>
#include <vector>

namespace printsdf {

namespace {

bool read_binary_file(const std::string& path, std::vector<unsigned char>* out) {
  std::ifstream in(path, std::ios::binary | std::ios::ate);
  if (!in) return false;
  const std::streamsize size = in.tellg();
  if (size <= 0) return false;
  in.seekg(0, std::ios::beg);
  out->resize(static_cast<std::size_t>(size));
  return static_cast<bool>(in.read(reinterpret_cast<char*>(out->data()), size));
}

float read_f32(const unsigned char* p) {
  float v = 0.0f;
  std::memcpy(&v, p, 4);
  return v;
}

std::uint32_t read_u32(const unsigned char* p) {
  std::uint32_t v = 0;
  std::memcpy(&v, p, 4);
  return v;
}

// "f 1/2/3 4/5/6 7/8/9" -> three 0-based vertex indices
bool parse_face(const std::string& line, int* a, int* b, int* c) {
  std::istringstream ss(line);
  std::string tag;
  ss >> tag;
  if (tag != "f") return false;
  int idx[3] = {0, 0, 0};
  for (int i = 0; i < 3; ++i) {
    std::string token;
    if (!(ss >> token)) return false;
    const std::size_t slash = token.find('/');
    if (slash != std::string::npos) token = token.substr(0, slash);
    idx[i] = std::atoi(token.c_str()) - 1;  // OBJ is 1-based
    if (idx[i] < 0) return false;
  }
  *a = idx[0];
  *b = idx[1];
  *c = idx[2];
  return true;
}

}  // namespace

bool looks_like_stl(const std::string& path) {
  std::string lower = path;
  std::transform(lower.begin(), lower.end(), lower.begin(),
                 [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return lower.size() >= 4 && lower.compare(lower.size() - 4, 4, ".stl") == 0;
}

bool read_obj(const std::string& path, Mesh* mesh) {
  std::ifstream in(path);
  if (!in || !mesh) return false;
  mesh->positions.clear();
  mesh->triangles.clear();
  std::string line;
  while (std::getline(in, line)) {
    if (line.rfind("v ", 0) == 0) {
      std::istringstream ss(line.substr(2));
      Vec3 p;
      if (!(ss >> p.x >> p.y >> p.z)) return false;
      mesh->positions.push_back(p);
    } else if (line.rfind("f ", 0) == 0) {
      int a = 0, b = 0, c = 0;
      if (!parse_face(line, &a, &b, &c)) return false;
      mesh->triangles.push_back({a, b, c});
    }
  }
  return !mesh->positions.empty() && !mesh->triangles.empty();
}

bool read_stl_binary(const std::string& path, Mesh* mesh) {
  std::vector<unsigned char> data;
  if (!read_binary_file(path, &data) || !mesh) return false;
  if (data.size() < 84) return false;
  const std::uint32_t count = read_u32(data.data() + 80);
  if (data.size() != 84u + 50ull * count) return false;  // exact size check: catches truncation

  mesh->positions.clear();
  mesh->triangles.clear();
  mesh->positions.reserve(static_cast<std::size_t>(count) * 3);
  mesh->triangles.reserve(count);
  // Binary STL stores every triangle with its own three vertices (no shared indices), so identical
  // positions must be welded before any topology check; otherwise each triangle looks like a
  // separate open component.
  std::map<std::tuple<float, float, float>, int> weld;
  auto vertex_index = [&](float x, float y, float z) {
    const auto key = std::make_tuple(x, y, z);
    const auto it = weld.find(key);
    if (it != weld.end()) return it->second;
    const int idx = static_cast<int>(mesh->positions.size());
    mesh->positions.push_back(Vec3(x, y, z));
    weld.emplace(key, idx);
    return idx;
  };
  const unsigned char* p = data.data() + 84;
  for (std::uint32_t i = 0; i < count; ++i, p += 50) {
    int idx[3] = {0, 0, 0};
    for (int v = 0; v < 3; ++v) {
      const unsigned char* q = p + 12 + v * 12;  // skip the face normal
      idx[v] = vertex_index(read_f32(q), read_f32(q + 4), read_f32(q + 8));
    }
    mesh->triangles.push_back({idx[0], idx[1], idx[2]});
  }
  return !mesh->triangles.empty();
}

ExportReport inspect_mesh(const Mesh& mesh) {
  ExportReport r;
  r.triangles = mesh.triangles.size();
  r.vertices = mesh.positions.size();
  if (mesh.triangles.empty()) return r;

  Aabb box;
  for (const Vec3& p : mesh.positions) box.expand(p);
  r.bbox_diagonal = length(box.hi - box.lo);

  // edges: count how many triangles use each undirected edge
  std::map<std::pair<int, int>, int> edge_use;
  double area_sum = 0.0;
  double edge_min = 1e30, edge_max = 0.0;
  for (const auto& t : mesh.triangles) {
    for (int e = 0; e < 3; ++e) {
      int a = t[e], b = t[(e + 1) % 3];
      if (a > b) std::swap(a, b);
      edge_use[{a, b}] += 1;
      const float len = length(mesh.positions[a] - mesh.positions[b]);
      edge_min = (std::min)(edge_min, static_cast<double>(len));
      edge_max = (std::max)(edge_max, static_cast<double>(len));
    }
    const Vec3 ab = mesh.positions[t[1]] - mesh.positions[t[0]];
    const Vec3 ac = mesh.positions[t[2]] - mesh.positions[t[0]];
    const float area = 0.5f * length(cross(ab, ac));
    if (area <= 1e-12f) ++r.degenerate;
    area_sum += area;
  }
  r.min_edge = static_cast<float>(edge_min);
  r.max_edge = static_cast<float>(edge_max);

  std::size_t boundary = 0;
  for (const auto& kv : edge_use) {
    if (kv.second == 1) ++boundary;
    if (kv.second > 2) ++r.edges_shared_wrongly;
  }
  r.euler_characteristic = static_cast<int>(r.vertices) - static_cast<int>(edge_use.size()) +
                           static_cast<int>(r.triangles);

  // winding: every triangle must appear once in each orientation; a consistent closed surface then
  // has volume > 0. We reuse analyse() for the signed volume.
  const MeshStats stats = analyse(mesh);
  r.winding_consistent = stats.closed && stats.volume > 0.0f;
  r.ok = stats.closed && boundary == 0 && r.edges_shared_wrongly == 0 && r.degenerate == 0 &&
         r.winding_consistent && r.euler_characteristic == 2;
  return r;
}

}  // namespace printsdf
