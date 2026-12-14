#pragma once

#include <array>
#include <string>
#include <vector>
#include <cstddef>

#include "printsdf/sdf.h"

namespace printsdf {

struct Mesh {
  std::vector<Vec3> positions;
  std::vector<std::array<int, 3>> triangles;

  std::size_t vertex_count() const { return positions.size(); }
  std::size_t triangle_count() const { return triangles.size(); }
};

struct MeshStats {
  int undirected_edges = 0;
  int boundary_edges = 0;      // used once: holes
  int nonmanifold_edges = 0;   // used more than twice
  int components = 0;
  float volume = 0.0f;         // signed volume via the divergence theorem
  bool closed = false;
};

// Dual-grid meshing ("naive surface nets"): one vertex per sign-changing cell, one quad per
// sign-changing grid edge. Closed and manifold for well-behaved fields, and far less table
// plumbing than Marching Cubes -- which stays the planned production exporter (M4).
Mesh surface_nets(const SdfNode& node, const Aabb& box, int resolution);

MeshStats analyse(const Mesh& mesh);

bool write_obj(const std::string& path, const Mesh& mesh);
bool write_stl(const std::string& path, const Mesh& mesh);

}  // namespace printsdf
