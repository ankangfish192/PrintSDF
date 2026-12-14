#pragma once

#include <string>

#include "printsdf/sdf.h"

namespace printsdf {

// Converts a closed triangle mesh (triangular OBJ or binary STL) into a sampled signed
// distance field. The mesh is normalized into the preset working volume first (centered
// at the origin, longest dimension 1.15), so imports orbit and frame like built-ins.
// Returns nullptr when the file cannot be read or contains no triangles.
NodePtr build_mesh_field(const std::string& path);

// Registry that keeps converted fields alive. build_base() rebuilds a scene that
// references an imported file from here without re-voxelizing it.
NodePtr registered_mesh_field(const std::string& path);
void remember_mesh_field(const std::string& path, NodePtr field);

}  // namespace printsdf
