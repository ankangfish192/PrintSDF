"""Evaluate the neural field: attribute accuracy, surface reconstruction, export validity.

The numbers here are the part-2 acceptance evidence:
  * signed-distance error (all samples and the |f| < 0.05 band)
  * sign accuracy on random volume samples (a proxy for occupancy agreement)
  * wall-thickness error against the part-1 directional probe (the "measured wall" calibre)
  * overhang / material accuracy
  * marching-cubes reconstruction: chamfer vs the analytic surface-nets mesh, volume error,
    watertightness of the exported mesh
"""

from __future__ import annotations

import json
import math
import time
from pathlib import Path

import numpy as np
import torch

from .dataset import SceneData
from .train import SceneTensors


@torch.no_grad()
def eval_grid(model, scene_idx: int, res: int, padding: float, device) -> tuple[np.ndarray, np.ndarray]:
    """Returns (f, axes) with f shaped (res,res,res), axes in normalised coordinates."""
    lo, hi = -1.0 - padding, 1.0 + padding
    axes = np.linspace(lo, hi, res, dtype=np.float32)
    gx, gy, gz = np.meshgrid(axes, axes, axes, indexing="ij")
    pts = np.stack([gx.ravel(), gy.ravel(), gz.ravel()], axis=1).astype(np.float32)
    out = np.empty(pts.shape[0], dtype=np.float32)
    chunk = 262144
    for start in range(0, pts.shape[0], chunk):
        x = torch.from_numpy(pts[start:start + chunk]).to(device)
        idx = torch.full((x.shape[0],), scene_idx, dtype=torch.long, device=device)
        out[start:start + chunk] = model(idx, x)["sdf"].cpu().numpy()
    return out.reshape(res, res, res), axes


def extract_mesh(model, scene: SceneData, scene_idx: int, res: int, device,
                 padding: float = 0.10) -> tuple[np.ndarray, np.ndarray]:
    """Marching cubes on the neural field, returned in model units."""
    from skimage import measure
    import trimesh

    f, axes = eval_grid(model, scene_idx, res, padding, device)
    spacing = float(axes[1] - axes[0])
    verts, faces, _normals, _values = measure.marching_cubes(f, level=0.0,
                                                             spacing=(spacing,) * 3)
    verts = axes[0] + verts  # index*spacing + origin
    verts_model = verts * scene.scale + np.asarray(scene.center, dtype=np.float32)
    mesh = trimesh.Trimesh(vertices=verts_model, faces=faces, process=False)
    if mesh.volume < 0.0:  # marching cubes can wind inward; align with the SDF convention
        mesh.invert()
    parts = mesh.split(only_watertight=False)
    if len(parts) > 1:
        areas = [p.area for p in parts]
        keep = [p for p, a in zip(parts, areas) if a >= 0.02 * max(areas)]
        if keep:
            mesh = trimesh.util.concatenate(keep)
    # Marching cubes emits near-coincident vertices; STL welding (by part 1's validator) then
    # turns them into zero-area triangles. Weld here first so the exported file re-imports clean.
    mesh.merge_vertices(digits_vertex=5)
    mesh.update_faces(mesh.nondegenerate_faces())
    mesh.remove_unreferenced_vertices()
    return (np.asarray(mesh.vertices, dtype=np.float32),
            np.asarray(mesh.faces, dtype=np.int64))


@torch.no_grad()
def predict_surface(model, scenes: list[SceneData], device) -> list[dict[str, np.ndarray]]:
    out = []
    for si, scene in enumerate(scenes):
        x = torch.from_numpy(scene.surf_x).to(device)
        idx = torch.full((x.shape[0],), si, dtype=torch.long, device=device)
        pred = model(idx, x)
        out.append({
            "thickness": pred["thickness"].cpu().numpy() * scene.scale,
            "medial": pred["medial"].cpu().numpy() * scene.scale,
            "overhang_cos": pred["overhang_cos"].cpu().numpy(),
            "material": pred["material_logits"].argmax(-1).cpu().numpy(),
            "sdf": pred["sdf"].cpu().numpy() * scene.scale,
        })
    return out


def _chamfer(a, b, samples: int = 50000, seed: int = 0) -> tuple[float, float]:
    import trimesh
    from scipy.spatial import cKDTree

    ta = trimesh.Trimesh(vertices=a[0], faces=a[1], process=False)
    tb = trimesh.Trimesh(vertices=b[0], faces=b[1], process=False)
    pa, _ = trimesh.sample.sample_surface(ta, samples, seed=seed)
    pb, _ = trimesh.sample.sample_surface(tb, samples, seed=seed)
    d_ab, _ = cKDTree(pb).query(pa)
    d_ba, _ = cKDTree(pa).query(pb)
    d = np.concatenate([d_ab, d_ba])
    return float(d.mean()), float(np.percentile(d, 95))


def evaluate(model, scenes: list[SceneData], out_dir: Path, device, recon_res: int = 96,
             log=print) -> dict:
    import trimesh

    out_dir.mkdir(parents=True, exist_ok=True)
    t0 = time.time()
    rows = []
    for si, scene in enumerate(scenes):
        data = SceneTensors(scene, torch.device(device))
        val = torch.nonzero(data.val_vol).squeeze(-1)
        x = data.vol_x[val]
        idx = torch.full((x.shape[0],), si, dtype=torch.long, device=device)
        with torch.no_grad():
            pred_f = model(idx, x)["sdf"]
        err = (pred_f - data.vol_f[val]).abs() * scene.scale
        band = data.vol_f[val].abs() < 0.05
        sign_acc = 100.0 * ((pred_f > 0) == (data.vol_f[val] > 0)).float().mean().item()

        val_s = torch.nonzero(data.val_surf).squeeze(-1)
        xs = data.surf_x[val_s]
        idx_s = torch.full((xs.shape[0],), si, dtype=torch.long, device=device)
        with torch.no_grad():
            ps = model(idx_s, xs)
        tmask = data.thickness_mask[val_s]
        t_err = ((ps["thickness"][tmask] - data.thickness[val_s][tmask]).abs()
                 * scene.scale).cpu().numpy() if tmask.any() else np.zeros(1)
        t_true = (data.thickness[val_s][tmask] * scene.scale).cpu().numpy() if tmask.any() else np.zeros(1)
        rel = np.abs(t_err) / np.maximum(t_true, 1e-6)
        mmask = data.medial_mask[val_s]
        md_err = ((ps["medial"][mmask] - data.medial[val_s][mmask]).abs() * scene.scale
                  ).mean().item() if mmask.any() else float("nan")
        omask = data.overhang_mask[val_s]
        if omask.any():
            ang_p = torch.rad2deg(torch.acos(torch.clamp(ps["overhang_cos"][omask], -1, 1)))
            ang_g = torch.rad2deg(torch.acos(torch.clamp(data.overhang_cos[val_s][omask], -1, 1)))
            oh_err = (ang_p - ang_g).abs().mean().item()
        else:
            oh_err = float("nan")
        mat_mask = data.material_mask[val_s]
        mat_acc = 100.0 * ((ps["material_logits"][mat_mask].argmax(-1)
                            == data.material[val_s][mat_mask]).float().mean().item()
                           if mat_mask.any() else float("nan"))

        cd_mean = cd_p95 = vol_n = vol_g = vol_rel = float("nan")
        watertight = False
        try:
            mesh_np = extract_mesh(model, scene, si, recon_res, device)
            analytic_path = out_dir / ".." / f"{scene.name}_mesh.obj"
            gt_mesh = trimesh.load(analytic_path, process=False)
            gt = (np.asarray(gt_mesh.vertices, dtype=np.float32), np.asarray(gt_mesh.faces))
            cd_mean, cd_p95 = _chamfer(mesh_np, gt)
            tri_neural = trimesh.Trimesh(vertices=mesh_np[0], faces=mesh_np[1], process=False)
            vol_n = float(tri_neural.volume)
            vol_g = float(gt_mesh.volume)
            vol_rel = 100.0 * (vol_n - vol_g) / max(abs(vol_g), 1e-9)
            watertight = bool(tri_neural.is_watertight and tri_neural.is_winding_consistent)
        except ValueError as exc:  # zero level set missing from the grid: an honest failure
            print(f"    {scene.name}: no zero crossing ({exc}); reconstruction skipped")

        row = {
            "scene": scene.name,
            "family": scene.family,
            "sdf_mae": float(err.mean().item()),
            "sdf_mae_band": float(err[band].mean().item()) if band.any() else float("nan"),
            "sign_acc": sign_acc,
            "thickness_mae": float(t_err.mean()),
            "thickness_rel": float(100.0 * rel.mean()),
            "medial_mae": md_err,
            "overhang_mae": oh_err,
            "material_acc": mat_acc,
            "chamfer_mean": cd_mean,
            "chamfer_p95": cd_p95,
            "volume_neural": vol_n,
            "volume_gt": vol_g,
            "volume_rel": vol_rel,
            "watertight": watertight,
        }
        rows.append(row)
        log(f"[{si + 1:2d}/{len(scenes)}] {scene.name:16s} sdf {row['sdf_mae_band']:.4f}  "
            f"sign {row['sign_acc']:.1f}%  t {row['thickness_rel']:.1f}%  "
            f"cd {row['chamfer_mean']:.4f}  vol {row['volume_rel']:+.1f}%  "
            f"wt {row['watertight']}")

    # Aggregate. Chamfer/volume/watertight only where both meshes exist.
    keys = ["sdf_mae", "sdf_mae_band", "sign_acc", "thickness_mae", "thickness_rel",
            "medial_mae", "overhang_mae", "chamfer_mean", "chamfer_p95", "volume_rel",
            "material_acc"]
    agg = {}
    for key in keys:
        vals = [r[key] for r in rows if not (isinstance(r[key], float) and math.isnan(r[key]))]
        agg[key] = ({"mean": float(np.mean(vals)), "std": float(np.std(vals))}
                    if vals else {"mean": float("nan"), "std": float("nan")})
    agg["watertight"] = int(sum(1 for r in rows if r["watertight"]))
    agg["scenes"] = len(rows)
    agg["elapsed_s"] = time.time() - t0

    (out_dir / "metrics.json").write_text(json.dumps({"rows": rows, "aggregate": agg}, indent=2),
                                          encoding="utf-8")
    with (out_dir / "metrics.csv").open("w", encoding="utf-8") as f:
        cols = list(rows[0].keys())
        f.write(",".join(cols) + "\n")
        for r in rows:
            f.write(",".join(str(r[c]) for c in cols) + "\n")
    log(f"aggregate: sdf(band) {agg['sdf_mae_band']['mean']:.5f}, "
        f"thickness {agg['thickness_rel']['mean']:.2f}%, "
        f"overhang {agg['overhang_mae']['mean']:.2f} deg, "
        f"chamfer {agg['chamfer_mean']['mean']:.4f}, "
        f"watertight {agg['watertight']}/{agg['scenes']}")
    return {"rows": rows, "aggregate": agg}
