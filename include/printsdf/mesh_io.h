#pragma once

#include <string>

#include "printsdf/mesh.h"

namespace printsdf {

// Independent readers: parse a file produced by write_obj / write_stl back into a Mesh.
// Used by `printsdf_cli validate` so an export is verified by re-reading the file, not by trusting
// the in-memory mesh that produced it.
bool read_obj(const std::string& path, Mesh* mesh);
bool read_stl_binary(const std::string& path, Mesh* mesh);

// True when the extension looks like STL (binary STL is what we write).
bool looks_like_stl(const std::string& path);

// Extra checks that analyse() does not cover.
struct ExportReport {
  std::size_t triangles = 0;
  std::size_t vertices = 0;
  std::size_t degenerate = 0;      // zero-area triangles
  std::size_t edges_shared_wrongly = 0;  // edges used by more than 2 triangles (non-manifold)
  int euler_characteristic = 0;    // V - E + F for the whole mesh
  float bbox_diagonal = 0.0f;
  float min_edge = 0.0f;
  float max_edge = 0.0f;
  bool winding_consistent = false;  // all triangles wound the same way (volume > 0 assumed)
  bool ok = false;
};

ExportReport inspect_mesh(const Mesh& mesh);

}  // namespace printsdf
