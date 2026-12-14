"""Part 2 end-to-end: record -> train -> evaluate -> export runtime artefacts.

    python -m neural.run_all                     # full run (records the dataset if missing)
    python -m neural.run_all --steps 2000        # shorter training
    python -m neural.run_all --skip-data         # reuse exp/data/neural

Outputs (all under exp/data/neural unless overridden):
    scenes/*.json                 scene catalogue
    <stem>_*.csv/.obj/.json       part-1-format recordings (one per scene)
    model.pt                      checkpoint (weights + latents + scene table)
    neural_sdf.ts / neural_sdf.onnx
    bake/<stem>.npz               per-scene 64^3 attribute volumes for the real-time viewer
    predicted/<stem>_thickness.*  per-vertex predicted thickness (PLY + CSV)
    eval/metrics.json|.csv        acceptance numbers
    figures/*.png                 report figures
"""

from __future__ import annotations

import argparse
import json
import os
import subprocess
import time
from pathlib import Path

import numpy as np
import torch

from .dataset import generate_dataset, load_all
from .evaluate import evaluate, extract_mesh, predict_surface
from .export import (benchmark, bake_scene, export_onnx, export_torchscript,
                     write_predicted_heatmap)
from .figures import heatmap_comparison, latent_map, reconstruction, training_curves
from .model import ModelConfig
from .scenes import build_catalogue, catalogue_summary
from .train import TrainConfig, load_model, train

REPO = Path(__file__).resolve().parents[1]


def _resolve_cli(explicit: str | None) -> Path:
    if explicit:
        return Path(explicit)
    for candidate in ("build/Release/printsdf_cli.exe", "build/printsdf_cli.exe",
                      "build/printsdf_cli"):
        path = REPO / candidate
        if path.exists():
            return path
    raise FileNotFoundError("printsdf_cli not found; build it or pass --cli")


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--data-dir", default=str(REPO / "exp" / "data" / "neural"))
    ap.add_argument("--cli", default=None)
    ap.add_argument("--resolution", type=int, default=96)
    ap.add_argument("--uniform", type=int, default=60000)
    ap.add_argument("--near", type=int, default=40000)
    ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("--skip-data", action="store_true")
    ap.add_argument("--force-data", action="store_true")
    ap.add_argument("--resume", action="store_true", help="reuse an existing model.pt")
    ap.add_argument("--steps", type=int, default=8000)
    ap.add_argument("--hidden", type=int, default=256)
    ap.add_argument("--layers", type=int, default=6)
    ap.add_argument("--latent", type=int, default=32)
    ap.add_argument("--device", default="cuda" if torch.cuda.is_available() else "cpu")
    ap.add_argument("--recon-res", type=int, default=96)
    args = ap.parse_args(argv)

    data_dir = Path(args.data_dir)
    data_dir.mkdir(parents=True, exist_ok=True)
    cli = _resolve_cli(args.cli)
    t_start = time.time()

    specs = build_catalogue(data_dir / "scenes")
    print(catalogue_summary(specs))
    expected = len(specs) * (args.uniform + args.near)
    print(f"scene catalogue: {len(specs)} scenes, {expected:,} volume samples planned")

    if not args.skip_data:
        generate_dataset(str(cli), REPO, data_dir, specs, resolution=args.resolution,
                         uniform=args.uniform, near=args.near, seed=args.seed,
                         force=args.force_data)
    else:
        print("reusing the recorded dataset")

    scenes = load_all(data_dir, specs, seed=args.seed)
    device = torch.device(args.device)
    cfg = ModelConfig(latent_dim=args.latent, hidden=args.hidden, layers=args.layers)
    tcfg = TrainConfig(steps=args.steps, device=args.device)
    if args.resume and (data_dir / "model.pt").exists():
        trained, ckpt = load_model(data_dir / "model.pt", device=args.device)
        print(f"resumed {data_dir / 'model.pt'} ({len(ckpt['scenes'])} scenes)")
    else:
        ckpt, trained = train(scenes, data_dir, cfg, tcfg)

    # Checkpoint round trip: the saved file must reproduce the in-memory model.
    reloaded, ckpt2 = load_model(data_dir / "model.pt", device=args.device)
    probe_x = torch.from_numpy(np.concatenate([s.surf_x[:256] for s in scenes[:4]])).to(device)
    probe_i = torch.cat([torch.full((256,), i, dtype=torch.long, device=device)
                         for i in range(4)])
    with torch.no_grad():
        a = trained(probe_i, probe_x)
        b = reloaded(probe_i, probe_x)
    ckpt_diff = max(float((a[k] - b[k]).abs().max()) for k in a)
    print(f"checkpoint: reloaded {data_dir / 'model.pt'}, max |diff| {ckpt_diff:.2e} "
          f"({'ok' if ckpt_diff < 1e-6 else 'FAIL'})")

    metrics = evaluate(reloaded, scenes, data_dir / "eval", device,
                       recon_res=args.recon_res)

    # ---- runtime artefacts -------------------------------------------------------------
    ts = export_torchscript(reloaded, data_dir / "neural_sdf.ts", device)
    onnx = export_onnx(reloaded, data_dir / "neural_sdf.onnx", device)
    speed = benchmark(reloaded, device)
    print(f"torchscript: max |diff| {ts['max_abs_diff']:.2e} ({'ok' if ts['ok'] else 'FAIL'})")
    print(f"onnx:        max |diff| {onnx['max_abs_diff']:.2e} ({'ok' if onnx['ok'] else 'FAIL'})")
    print(f"throughput:  {speed['points_per_s']:,.0f} points/s "
          f"({speed['median_ms']:.1f} ms per 1M points, {speed['device']})")

    bake_dir = data_dir / "bake"
    bake_dir.mkdir(exist_ok=True)
    for si, scene in enumerate(scenes):
        baked = bake_scene(reloaded, scene, si, res=64, device=device)
        np.savez_compressed(bake_dir / f"{scene.name}.npz", **baked,
                            name=np.array(scene.name), family=np.array(scene.family))
    print(f"baked {len(scenes)} scenes at 64^3 into {bake_dir}")

    preds = predict_surface(reloaded, scenes, device)
    demo = {"p4_cup", "p6_bridge", "p5_shell", "s2_sphere_carve", "p3_dumbbell",
            "s4_cup_carve"}
    pred_dir = data_dir / "predicted"
    for si, scene in enumerate(scenes):
        if scene.name in demo:
            write_predicted_heatmap(reloaded, scene, si, device, pred_dir, "thickness")
            write_predicted_heatmap(reloaded, scene, si, device, pred_dir, "overhang_cos")

    # Export a neural mesh to STL and let part 1's independent validator re-read it. This is the
    # crossing from "the model looks right" to "a file on disk re-imports as one printable solid".
    import trimesh

    export_dir = data_dir / "exports"
    export_dir.mkdir(exist_ok=True)
    export_checks = {}
    # Genus-0 scenes: the validator's "one printable solid" verdict requires Euler == 2.
    for name in ("p4_cup", "p6_bridge", "p3_dumbbell"):
        si = next(i for i, s in enumerate(scenes) if s.name == name)
        verts, faces = extract_mesh(reloaded, scenes[si], si, max(args.recon_res, 128), device)
        stl = export_dir / f"{name}.stl"
        trimesh.Trimesh(vertices=verts, faces=faces, process=False).export(stl)
        # Relative ASCII path: the CLI's narrow fopen cannot open the Chinese absolute path.
        rel_stl = os.path.relpath(stl, Path.cwd())
        proc = subprocess.run([str(cli), "validate", rel_stl], capture_output=True, text=True)
        ok = "verdict: PASS" in proc.stdout
        export_checks[name] = {
            "stl": str(stl),
            "pass": ok,
            "verdict": next((ln.strip() for ln in proc.stdout.splitlines()
                             if "verdict:" in ln), "missing"),
        }
        print(f"stl {name}: {'PASS' if ok else 'FAIL'} ({export_checks[name]['verdict']})")

    # ---- figures -----------------------------------------------------------------------
    fig_dir = data_dir / "figures"
    fig_dir.mkdir(exist_ok=True)
    training_curves(ckpt["history"], fig_dir / "training.png")
    heatmap_comparison(scenes, preds, ["p4_cup", "p6_bridge", "s2_sphere_carve"],
                       fig_dir / "heatmap.png")
    with torch.no_grad():
        latents = reloaded.latents.weight.detach().cpu().numpy()
    latent_map(latents, scenes, fig_dir / "latent.png")
    recon_meshes = {}
    for name in ("p4_cup", "p6_bridge", "p5_shell"):
        si = next(i for i, s in enumerate(scenes) if s.name == name)
        verts, faces = extract_mesh(reloaded, scenes[si], si, 56, device)
        recon_meshes[name] = (verts, faces)
    reconstruction(scenes, recon_meshes, fig_dir / "reconstruction.png",
                   ["p4_cup", "p6_bridge", "p5_shell"])

    summary = {
        "scenes": len(scenes),
        "volume_samples": int(sum(s.num_volume for s in scenes)),
        "surface_samples": int(sum(s.num_surface for s in scenes)),
        "model": {"latent_dim": args.latent, "hidden": args.hidden, "layers": args.layers},
        "train_steps": args.steps,
        "torchscript": ts,
        "onnx": onnx,
        "throughput": speed,
        "exported_meshes": export_checks,
        "eval": metrics["aggregate"],
        "elapsed_s": time.time() - t_start,
    }
    (data_dir / "p2_summary.json").write_text(json.dumps(summary, indent=2), encoding="utf-8")
    print(f"done in {summary['elapsed_s']:.0f}s -> {data_dir}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
