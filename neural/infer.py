"""Small runtime API for parts 3 and 4.

Part 3 (real-time heatmap) has two options:
  * `run_baked(...)` -- trilinearly sample the 64^3 `.npz` volumes written by run_all; no
    PyTorch in the render loop, and the arrays are already in normalised coordinates.
  * `NeuralSDFModel.query(...)` -- evaluate the network directly on a point batch (GPU), for
    per-pixel queries or when a finer grid is needed.

Part 4 (mesh export / slicing) can call `NeuralSDFModel.mesh_scene(...)`, which returns the
zero level set as vertices/faces in model units (1 unit = 1 mm in the slicer, as part 1).
"""

from __future__ import annotations

from pathlib import Path

import numpy as np
import torch

from .model import ModelConfig, NeuralSDF


class NeuralSDFModel:
    def __init__(self, ckpt_path: str | Path, device: str | None = None):
        self.device = torch.device(device or ("cuda" if torch.cuda.is_available() else "cpu"))
        ckpt = torch.load(Path(ckpt_path), map_location=self.device, weights_only=False)
        self.model = NeuralSDF(len(ckpt["scenes"]), ModelConfig(**ckpt["model_config"]))
        self.model.load_state_dict(ckpt["state_dict"])
        self.model.to(self.device).eval()
        self.scenes = ckpt["scenes"]
        self.index = {s["name"]: i for i, s in enumerate(self.scenes)}

    def scene_index(self, name: str) -> int:
        return self.index[name]

    def scene_meta(self, name: str) -> dict:
        return self.scenes[self.scene_index(name)]

    @torch.no_grad()
    def query(self, scene: str, points: np.ndarray) -> dict[str, np.ndarray]:
        """points: (N,3) in model units. Returns SDF/thickness/medial in model units,
        overhang as degrees, and the predicted material id."""
        meta = self.scene_meta(scene)
        center = np.asarray(meta["center"], dtype=np.float32)
        scale = float(meta["scale"])
        x = torch.from_numpy(((np.asarray(points, dtype=np.float32) - center) / scale)
                             .astype(np.float32)).to(self.device)
        idx = torch.full((x.shape[0],), self.scene_index(scene), dtype=torch.long,
                         device=self.device)
        o = self.model(idx, x)
        return {
            "sdf": o["sdf"].cpu().numpy() * scale,
            "thickness": o["thickness"].cpu().numpy() * scale,
            "medial": o["medial"].cpu().numpy() * scale,
            "overhang_deg": np.rad2deg(np.arccos(np.clip(
                o["overhang_cos"].cpu().numpy(), -1.0, 1.0))),
            "material": o["material_logits"].argmax(-1).cpu().numpy(),
        }

    def mesh_scene(self, scene: str, resolution: int = 128, padding: float = 0.10):
        from .evaluate import extract_mesh

        meta = self.scene_meta(scene)
        data = type("S", (), {})()
        data.name = scene
        data.center = np.asarray(meta["center"], dtype=np.float32)
        data.scale = float(meta["scale"])
        verts, faces = extract_mesh(self.model, data, self.scene_index(scene), resolution,
                                    self.device, padding)
        return verts, faces


def run_baked(bake_dir: str | Path, scene: str) -> dict[str, np.ndarray]:
    """Loads a 64^3 attribute volume; arrays are in normalised coordinates ([-1,1] + padding)."""
    path = Path(bake_dir) / f"{scene}.npz"
    with np.load(path, allow_pickle=False) as npz:
        return {k: npz[k] for k in npz.files}
