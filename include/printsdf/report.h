#pragma once

#include <string>
#include <vector>

#include "printsdf/mesh.h"

namespace printsdf {

// Model-level export / printability precheck. Built on top of MeshStats but adds the
// things the downstream pipeline (P5 export validation) actually needs: how many hole
// rings the boundary forms, the surface area, the bounding box, and a plain verdict.
struct MeshReport {
  std::size_t vertices = 0;
  std::size_t triangles = 0;
  int undirected_edges = 0;
  int boundary_edges = 0;   // edges used by exactly one triangle
  int boundary_loops = 0;   // connected rings of boundary edges == number of holes
  int nonmanifold_edges = 0;
  int components = 0;
  float volume = 0.0f;      // signed, divergence theorem
  float surface_area = 0.0f;
  Aabb bounds;
  bool closed = false;      // no boundary, no non-manifold
  bool orientation_ok = false;  // volume >= 0 -> outward normals
  bool watertight = false;  // closed && orientation_ok

  // Human-readable reasons why the model is not export-ready. Empty when exportable().
  std::vector<std::string> issues;

  bool exportable() const { return vertices > 0 && closed && orientation_ok; }
};

MeshReport make_mesh_report(const Mesh& mesh);

// Pretty text and compact JSON serialisations of a report.
std::string mesh_report_to_text(const MeshReport& report);
std::string mesh_report_to_json(const MeshReport& report);

// Writes <prefix>_report.txt and <prefix>_report.json. Creates the parent directory.
bool write_mesh_report(const std::string& prefix, const MeshReport& report);

}  // namespace printsdf
