"""Export the learned zero level set of one scene as OBJ/STL (part 4 input).

    python -m neural.export_mesh --scene p4_cup --out exp/data/neural/exports/p4_cup.stl
    printsdf_cli validate exp/data/neural/exports/p4_cup.stl

The mesh is in model units (1 unit = 1 mm), so part 1's slicer-scale hint still applies.
"""

from __future__ import annotations

import argparse
from pathlib import Path

import numpy as np

from .infer import NeuralSDFModel


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--ckpt", default="exp/data/neural/model.pt")
    ap.add_argument("--scene", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--resolution", type=int, default=128)
    ap.add_argument("--device", default=None)
    args = ap.parse_args(argv)

    import trimesh

    model = NeuralSDFModel(args.ckpt, device=args.device)
    verts, faces = model.mesh_scene(args.scene, resolution=args.resolution)
    mesh = trimesh.Trimesh(vertices=verts, faces=faces, process=False)
    out = Path(args.out)
    out.parent.mkdir(parents=True, exist_ok=True)
    mesh.export(out)
    print(f"{args.scene}: {len(verts)} vertices, {len(faces)} triangles -> {out}")
    print(f"  watertight {mesh.is_watertight}  winding {mesh.is_winding_consistent}  "
          f"volume {mesh.volume:.4f}  bbox {np.round(mesh.extents, 3).tolist()}")
    return 0 if mesh.is_watertight else 1


if __name__ == "__main__":
    raise SystemExit(main())
