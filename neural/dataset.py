"""Record (via the part-1 CLI) and load the neural training set.

The on-disk contract is intentionally the part-1 contract:

  <stem>_surface.csv   per-vertex attributes, exactly the `heatmap` CSV columns
  <stem>_volume.csv    x,y,z,distance for uniform / on-surface / near-surface points
  <stem>_mesh.obj      the analytic surface-nets mesh (ground truth for reconstruction)
  <stem>_dataset.json  bounds, counts, seed, timings
  <stem>_scene.json    the scene that produced the sample (reproducibility)

Everything here is deterministic for a fixed seed.
"""

from __future__ import annotations

import json
import subprocess
import sys
import time
import zlib
from dataclasses import dataclass, field
from pathlib import Path

import numpy as np

from .scenes import SceneSpec

SURFACE_COLUMNS = [
    "x", "y", "z", "distance", "material", "source",
    "nx", "ny", "nz", "normal_exit", "normal_resolved",
    "min_exit", "medial_2f", "overhang_deg", "overhang_candidate",
    "feature_radius", "known",
]


@dataclass(eq=False)
class SceneData:
    name: str
    family: str
    label: str
    center: np.ndarray          # (3,) model-unit offset
    scale: float                # model-unit half-extent used to normalise
    vol_x: np.ndarray           # (N,3) float32, normalised to roughly [-1,1]
    vol_f: np.ndarray           # (N,)   float32, normalised signed distance
    surf_x: np.ndarray          # (M,3) float32
    surf_f: np.ndarray          # (M,)   float32 (residual, ~0)
    surf_normal: np.ndarray     # (M,3)
    thickness: np.ndarray       # (M,)   float32, normalised
    thickness_known: np.ndarray  # (M,)  bool
    medial: np.ndarray          # (M,)   float32, normalised
    medial_known: np.ndarray    # (M,)   bool
    overhang_cos: np.ndarray    # (M,)   float32 in [-1,1]
    overhang_known: np.ndarray  # (M,)   bool
    material: np.ndarray        # (M,)   int64, -1 = untagged
    val_vol: np.ndarray         # (N,)   bool
    val_surf: np.ndarray        # (M,)   bool
    meta: dict = field(default_factory=dict)

    @property
    def num_volume(self) -> int:
        return int(self.vol_x.shape[0])

    @property
    def num_surface(self) -> int:
        return int(self.surf_x.shape[0])


def dataset_paths(data_dir: Path, stem: str) -> dict[str, Path]:
    return {
        "surface": data_dir / f"{stem}_surface.csv",
        "volume": data_dir / f"{stem}_volume.csv",
        "mesh": data_dir / f"{stem}_mesh.obj",
        "meta": data_dir / f"{stem}_dataset.json",
        "scene": data_dir / f"{stem}_scene.json",
    }


def generate_dataset(cli: str, repo: Path, data_dir: Path, specs: list[SceneSpec],
                     resolution: int = 96, uniform: int = 60000, near: int = 40000,
                     seed: int = 1, force: bool = False, scene_seed: int = 1) -> None:
    """Runs `printsdf_cli dataset` once per scene. Skips a scene whose meta already matches."""
    data_dir.mkdir(parents=True, exist_ok=True)
    cli = str(Path(cli).resolve())
    for i, spec in enumerate(specs):
        paths = dataset_paths(data_dir, spec.name)
        if not force and paths["meta"].exists() and paths["volume"].exists():
            meta = json.loads(paths["meta"].read_text(encoding="utf-8"))
            if (meta.get("resolution") == resolution and meta.get("seed") == seed
                    and meta.get("volume_points") == uniform + near):
                print(f"[{i + 1:2d}/{len(specs)}] {spec.name}: cached")
                continue
        if not Path(spec.arg).exists() and not spec.arg.isdigit():
            raise FileNotFoundError(f"{spec.name}: scene argument {spec.arg!r} is missing")
        print(f"[{i + 1:2d}/{len(specs)}] {spec.name}: recording ({spec.label})")
        cmd = [cli, "dataset", str(paths["volume"]).replace("_volume.csv", ""), spec.arg,
               str(resolution), str(uniform), str(near), str(seed)]
        t0 = time.time()
        proc = subprocess.run(cmd, cwd=str(repo), capture_output=True, text=True)
        if proc.returncode != 0:
            sys.stderr.write(proc.stdout + proc.stderr)
            raise RuntimeError(f"{spec.name}: dataset command failed")
        print(f"          {time.time() - t0:.1f}s  " + proc.stdout.strip().splitlines()[0])

    index = {
        "format": "printsdf-neural-index/1",
        "seed": seed,
        "scene_seed": scene_seed,
        "resolution": resolution,
        "uniform_samples": uniform,
        "near_surface_samples": near,
        "scenes": [{"name": s.name, "arg": str(s.arg), "family": s.family, "label": s.label}
                   for s in specs],
    }
    (data_dir / "dataset_index.json").write_text(json.dumps(index, indent=2), encoding="utf-8")


def _split(mask_size: int, seed: int, val_fraction: float = 0.05) -> np.ndarray:
    rng = np.random.default_rng(seed)
    order = rng.permutation(mask_size)
    n_val = max(32, int(round(mask_size * val_fraction)))
    val = np.zeros(mask_size, dtype=bool)
    val[order[:n_val]] = True
    return val


def load_scene(data_dir: Path, spec: SceneSpec, seed: int = 1) -> SceneData:
    import pandas as pd

    paths = dataset_paths(data_dir, spec.name)
    meta = json.loads(paths["meta"].read_text(encoding="utf-8"))
    lo = np.asarray(meta["bounds"]["lo"], dtype=np.float64)
    hi = np.asarray(meta["bounds"]["hi"], dtype=np.float64)
    center = (0.5 * (lo + hi)).astype(np.float32)
    scale = float(np.max(hi - lo)) * 0.5
    if scale <= 0.0:
        raise ValueError(f"{spec.name}: degenerate bounds")

    volume = pd.read_csv(paths["volume"], dtype=np.float32)
    surface = pd.read_csv(paths["surface"], usecols=SURFACE_COLUMNS, dtype=np.float32)

    vol_x = ((volume[["x", "y", "z"]].to_numpy(np.float32) - center) / scale).astype(np.float32)
    vol_f = (volume["distance"].to_numpy(np.float32) / scale).astype(np.float32)

    surf_x = ((surface[["x", "y", "z"]].to_numpy(np.float32) - center) / scale).astype(np.float32)
    surf_f = (surface["distance"].to_numpy(np.float32) / scale).astype(np.float32)
    normal = surface[["nx", "ny", "nz"]].to_numpy(np.float32)

    thickness = surface["normal_exit"].to_numpy(np.float32) / scale
    thickness_known = (surface["normal_resolved"].to_numpy(np.float32) > 0.5) & (thickness > 0)
    medial = surface["medial_2f"].to_numpy(np.float32) / scale
    medial_known = surface["known"].to_numpy(np.float32) > 0.5
    if not np.any(medial_known):
        medial_known = medial > 0

    deg = np.clip(surface["overhang_deg"].to_numpy(np.float32), 0.0, 180.0)
    overhang_cos = np.cos(np.deg2rad(deg)).astype(np.float32)
    overhang_known = np.ones_like(overhang_cos, dtype=bool)

    material = surface["material"].to_numpy(np.int64)

    # crc32, not hash(): Python randomises str hashes per process, which would silently change
    # the train/val split between runs.
    stable = zlib.crc32(spec.name.encode("utf-8")) % 1000
    val_vol = _split(vol_x.shape[0], seed * 1000 + stable)
    val_surf = _split(surf_x.shape[0], seed * 1000 + stable + 7)

    return SceneData(
        name=spec.name, family=spec.family, label=spec.label,
        center=center.astype(np.float32), scale=float(scale),
        vol_x=vol_x, vol_f=vol_f,
        surf_x=surf_x, surf_f=surf_f, surf_normal=normal,
        thickness=thickness, thickness_known=thickness_known,
        medial=medial, medial_known=medial_known,
        overhang_cos=overhang_cos, overhang_known=overhang_known,
        material=material, val_vol=val_vol, val_surf=val_surf, meta=meta,
    )


def load_all(data_dir: Path, specs: list[SceneSpec], seed: int = 1) -> list[SceneData]:
    scenes = []
    for i, spec in enumerate(specs):
        t0 = time.time()
        scenes.append(load_scene(data_dir, spec, seed=seed))
        print(f"[{i + 1:2d}/{len(specs)}] {spec.name}: "
              f"{scenes[-1].num_volume} volume, {scenes[-1].num_surface} surface "
              f"({time.time() - t0:.1f}s)")
    return scenes
