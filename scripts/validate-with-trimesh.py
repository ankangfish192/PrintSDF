"""Independent third-party validation with trimesh (not our code).

Usage:
    python scripts/validate-with-trimesh.py out.obj out.stl

Checks, for every file:
  - watertight / winding consistent / positive volume / body count
  - Euler number (2 = genus 0 closed surface) and degenerate faces
  - bounds and size, so the numbers can be compared with `printsdf_cli validate`

Exit code is non-zero if any file is not a single watertight, positively-oriented solid.
"""
import sys
import numpy as np

try:
    import trimesh
except ImportError:
    sys.exit("trimesh is required:  python -m pip install trimesh")


def check(path):
    mesh = trimesh.load(path, force="mesh", process=False)
    # trimesh keeps the raw STL soup unless it is merged; merge to get real topology
    mesh.merge_vertices()

    bounds = mesh.bounds
    size = bounds[1] - bounds[0]
    bodies = mesh.split(only_watertight=False)
    euler = mesh.euler_number
    degenerate = int(np.sum(mesh.area_faces <= 0))

    print(f"== {path}")
    print(f"   vertices {len(mesh.vertices)}  faces {len(mesh.faces)}")
    print(f"   watertight {mesh.is_watertight}  winding consistent {mesh.is_winding_consistent}")
    print(f"   volume {mesh.volume:.6f}  area {mesh.area:.4f}")
    print(f"   euler number {euler}  bodies {len(bodies)}  degenerate faces {degenerate}")
    print(f"   bounds {np.round(bounds[0], 4)} .. {np.round(bounds[1], 4)}   size {np.round(size, 4)}")

    ok = (
        mesh.is_watertight
        and mesh.is_winding_consistent
        and mesh.volume > 0
        and len(bodies) == 1
        and euler == 2
        and degenerate == 0
    )
    print(f"   verdict {'PASS' if ok else 'FAIL'} (watertight, manifold, genus 0, single body)")
    return ok


def main():
    paths = sys.argv[1:]
    if not paths:
        sys.exit("usage: python scripts/validate-with-trimesh.py <file.obj|file.stl> [...]")
    results = [check(p) for p in paths]
    print(f"\n{sum(results)}/{len(results)} files pass independent validation")
    sys.exit(0 if all(results) else 1)


if __name__ == "__main__":
    main()
