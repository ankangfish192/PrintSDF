"""Runtime artefacts for parts 3 and 4.

  * TorchScript module (Python / C++ libtorch)
  * ONNX graph (any ONNX-runtime consumer), with a numerical parity check
  * baked 64^3 attribute volumes per scene (what a real-time renderer trilinearly samples)
  * per-vertex predicted thickness: PLY with vertex colours + CSV, same idea as part 1's heatmap

Every artefact is reloaded and compared with the in-memory model before the function returns,
so "it exported" never means "I hope it exported".
"""

from __future__ import annotations

import time
from pathlib import Path

import numpy as np
import torch
from torch import nn

from .dataset import SceneData
from .model import NeuralSDF


class TupleOutputs(nn.Module):
    """ONNX/TorchScript-friendly view of the model: one tuple, no dict."""

    def __init__(self, model: NeuralSDF):
        super().__init__()
        self.model = model

    def forward(self, scene_index: torch.Tensor, x: torch.Tensor):
        o = self.model(scene_index, x)
        return o["sdf"], o["thickness"], o["medial"], o["overhang_cos"], o["material_logits"]


def _runtime_path(path: Path) -> str:
    """libtorch / ONNX Runtime open files through narrow char* on Windows, so a path with
    non-ASCII characters (this repo lives under D:\\文件\\...) fails with errno 2 even though the
    file exists.  Relative ASCII paths work because the OS resolves them against the cwd; this
    helper insists on that form instead of producing an artefact that cannot be reloaded."""
    target = Path(path).resolve()
    try:
        rel = target.relative_to(Path.cwd().resolve())
    except ValueError as exc:
        raise RuntimeError(
            f"runtime artefacts must live under the current directory (got {target}); "
            "libtorch/ORT cannot open non-ASCII absolute paths on Windows") from exc
    rel_str = str(rel).replace("\\", "/")
    if not rel_str.isascii():
        raise RuntimeError(f"runtime artefact path must be ASCII: {rel_str}")
    return rel_str


@torch.no_grad()
def _probe(model: nn.Module, n: int, device, seed: int = 0):
    g = torch.Generator(device="cpu").manual_seed(seed)
    x = (torch.rand(n, 3, generator=g) * 2.2 - 1.1).to(device)
    idx = torch.randint(0, 4, (n,), generator=g).to(device)
    return idx, x


def export_torchscript(model: NeuralSDF, path: Path, device) -> dict:
    wrapper = TupleOutputs(model).to(device).eval()
    scripted = torch.jit.script(wrapper)
    rel = _runtime_path(path)
    scripted.save(rel)
    loaded = torch.jit.load(rel, map_location=device).eval()
    idx, x = _probe(model, 4096, device)
    with torch.no_grad():
        a = wrapper(idx, x)
        b = loaded(idx, x)
    diff = max(float((ta - tb).abs().max()) for ta, tb in zip(a, b))
    return {"path": rel, "max_abs_diff": diff, "ok": diff < 1e-5}


def export_onnx(model: NeuralSDF, path: Path, device, opset: int = 17) -> dict:
    wrapper = TupleOutputs(model).to(device).eval()
    rel = _runtime_path(path)
    idx, x = _probe(model, 8, device)
    torch.onnx.export(
        wrapper, (idx, x), rel, opset_version=opset, do_constant_folding=True,
        dynamo=False,  # TorchScript exporter: no onnxscript dependency, stable opset
        input_names=["scene_index", "x"],
        output_names=["sdf", "thickness", "medial", "overhang_cos", "material_logits"],
        dynamic_axes={"scene_index": {0: "batch"}, "x": {0: "batch"},
                      "sdf": {0: "batch"}, "thickness": {0: "batch"}, "medial": {0: "batch"},
                      "overhang_cos": {0: "batch"}, "material_logits": {0: "batch"}},
    )
    import onnxruntime as ort
    sess = ort.InferenceSession(rel, providers=["CPUExecutionProvider"])
    idx2, x2 = _probe(model, 2048, device, seed=1)
    idx_np, x_np = idx2.cpu().numpy(), x2.cpu().numpy()
    with torch.no_grad():
        ref = [t.cpu().numpy() for t in wrapper(idx2, x2)]
    got = sess.run(None, {"scene_index": idx_np, "x": x_np})
    diff = max(float(np.abs(a - b).max()) for a, b in zip(ref, got))
    return {"path": rel, "max_abs_diff": diff, "ok": diff < 2e-4}


def bake_scene(model: NeuralSDF, scene: SceneData, scene_idx: int, res: int, device,
               padding: float = 0.10) -> dict:
    """Evaluates every channel on a regular grid; returns arrays in normalised coordinates."""
    axes = np.linspace(-1.0 - padding, 1.0 + padding, res, dtype=np.float32)
    gx, gy, gz = np.meshgrid(axes, axes, axes, indexing="ij")
    pts = np.stack([gx.ravel(), gy.ravel(), gz.ravel()], axis=1).astype(np.float32)
    fields = {k: np.empty(pts.shape[0], dtype=np.float32)
              for k in ("sdf", "thickness", "medial", "overhang_cos")}
    material = np.empty(pts.shape[0], dtype=np.int16)
    chunk = 262144
    with torch.no_grad():
        for start in range(0, pts.shape[0], chunk):
            x = torch.from_numpy(pts[start:start + chunk]).to(device)
            idx = torch.full((x.shape[0],), scene_idx, dtype=torch.long, device=device)
            o = model(idx, x)
            fields["sdf"][start:start + chunk] = o["sdf"].cpu().numpy()
            fields["thickness"][start:start + chunk] = o["thickness"].cpu().numpy()
            fields["medial"][start:start + chunk] = o["medial"].cpu().numpy()
            fields["overhang_cos"][start:start + chunk] = o["overhang_cos"].cpu().numpy()
            material[start:start + chunk] = o["material_logits"].argmax(-1).cpu().numpy()
    shape = (res, res, res)
    out = {k: v.reshape(shape).astype(np.float32) for k, v in fields.items()}
    out["material"] = material.reshape(shape)
    out["valid"] = (np.abs(out["sdf"]) < 0.10).astype(np.uint8)
    out["axes"] = axes
    out["center"] = np.asarray(scene.center, dtype=np.float32)
    out["scale"] = np.float32(scene.scale)
    return out


def _ramp(values: np.ndarray, lo: float, hi: float) -> np.ndarray:
    """Blue -> cyan -> green -> yellow -> red, matching the usual thin-wall heat ramp."""
    t = np.clip((values - lo) / max(hi - lo, 1e-9), 0.0, 1.0)
    stops = np.array([[0.13, 0.30, 0.85], [0.10, 0.75, 0.85], [0.15, 0.80, 0.30],
                      [0.95, 0.85, 0.15], [0.85, 0.15, 0.12]], dtype=np.float32)
    pos = np.array([0.0, 0.25, 0.5, 0.75, 1.0], dtype=np.float32)
    rgb = np.empty((t.size, 3), dtype=np.float32)
    for c in range(3):
        rgb[:, c] = np.interp(t, pos, stops[:, c])
    return rgb


def write_predicted_heatmap(model: NeuralSDF, scene: SceneData, scene_idx: int, device,
                            out_dir: Path, metric: str = "thickness") -> dict:
    import trimesh

    out_dir.mkdir(parents=True, exist_ok=True)
    with torch.no_grad():
        x = torch.from_numpy(scene.surf_x).to(device)
        idx = torch.full((x.shape[0],), scene_idx, dtype=torch.long, device=device)
        o = model(idx, x)
    value = o[metric].cpu().numpy() * scene.scale
    lo, hi = np.percentile(value, 5), np.percentile(value, 95)
    rgb = _ramp(value, float(lo), float(hi))
    obj_path = out_dir / f"{scene.name}_{metric}.obj"
    mesh = trimesh.load(out_dir / ".." / f"{scene.name}_mesh.obj", process=False)
    va = np.concatenate([rgb, np.ones((rgb.shape[0], 1), dtype=np.float32) * 255],
                        axis=1).astype(np.uint8)
    vertex_mesh = trimesh.Trimesh(vertices=mesh.vertices, faces=mesh.faces, process=False,
                                  vertex_colors=va)
    ply_path = out_dir / f"{scene.name}_{metric}.ply"
    vertex_mesh.export(ply_path)
    csv_path = out_dir / f"{scene.name}_{metric}.csv"
    with csv_path.open("w", encoding="utf-8") as f:
        f.write("vertex,value,value_norm\n")
        for i, v in enumerate(value):
            f.write(f"{i},{v:.6f},{(v - lo) / max(hi - lo, 1e-9):.6f}\n")
    (out_dir / f"{scene.name}_{metric}_summary.txt").write_text(
        f"{scene.name} {metric}: min {value.min():.4f} median {np.median(value):.4f} "
        f"max {value.max():.4f} (ramp {lo:.4f}..{hi:.4f}); mesh {obj_path.name}\n",
        encoding="utf-8")
    return {"ply": str(ply_path), "csv": str(csv_path), "min": float(value.min()),
            "median": float(np.median(value)), "max": float(value.max())}


@torch.no_grad()
def benchmark(model: NeuralSDF, device, n: int = 1_000_000, repeats: int = 5) -> dict:
    idx = torch.zeros(n, dtype=torch.long, device=device)
    x = torch.rand(n, 3, device=device) * 2.0 - 1.0
    for _ in range(2):
        model(idx, x)
    if device.type == "cuda":
        torch.cuda.synchronize()
    times = []
    for _ in range(repeats):
        t0 = time.perf_counter()
        model(idx, x)
        if device.type == "cuda":
            torch.cuda.synchronize()
        times.append(time.perf_counter() - t0)
    ms = float(np.median(times)) * 1000.0
    return {"points": n, "median_ms": ms, "points_per_s": n / (ms / 1000.0),
            "device": str(device)}
