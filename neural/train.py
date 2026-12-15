"""Train the part-2 neural SDF + attributes auto-decoder.

One latent code per scene; the shared MLP is trained jointly on all scenes.  The SDF loss is
DeepSDF's clamped L1 so that far-field samples cannot dominate; attribute losses are masked by
the "known" flags part 1 records.
"""

from __future__ import annotations

import json
import random
import time
from dataclasses import asdict, dataclass
from pathlib import Path

import numpy as np
import torch
from torch import nn

from .dataset import SceneData
from .model import ModelConfig, NeuralSDF, clamped_l1, count_parameters, overhang_degrees


@dataclass
class TrainConfig:
    steps: int = 8000
    batch_sdf: int = 2048
    batch_surf: int = 1024
    scenes_per_step: int = 4
    lr: float = 1e-3
    latent_lr: float = 1e-2
    latent_weight_decay: float = 1e-4
    sdf_delta: float = 0.1
    w_sdf: float = 1.0
    w_thickness: float = 0.3
    w_medial: float = 0.15
    w_overhang: float = 0.1
    w_material: float = 0.05
    w_sign: float = 0.10
    sign_margin: float = 0.02
    val_every: int = 1000
    val_points: int = 4000
    seed: int = 0
    device: str = "cuda" if torch.cuda.is_available() else "cpu"


class SceneTensors:
    """One scene's train/val tensors on the target device."""

    def __init__(self, scene: SceneData, device: torch.device):
        def t(a, dtype=torch.float32):
            return torch.as_tensor(np.ascontiguousarray(a), dtype=dtype, device=device)

        self.name = scene.name
        self.center = scene.center
        self.scale = scene.scale
        self.vol_x = t(scene.vol_x)
        self.vol_f = t(scene.vol_f)
        self.val_vol = t(scene.val_vol, torch.bool)
        self.surf_x = t(scene.surf_x)
        self.surf_f = t(scene.surf_f)
        self.thickness = t(scene.thickness)
        self.thickness_mask = t(scene.thickness_known, torch.bool)
        self.medial = t(scene.medial)
        self.medial_mask = t(scene.medial_known, torch.bool)
        self.overhang_cos = t(scene.overhang_cos)
        self.overhang_mask = t(scene.overhang_known, torch.bool)
        self.material = t(np.maximum(scene.material, 0), torch.long)
        self.material_mask = t(scene.material >= 0, torch.bool)
        self.val_surf = t(scene.val_surf, torch.bool)

        self.train_vol_idx = torch.nonzero(~self.val_vol).squeeze(-1)
        self.train_surf_idx = torch.nonzero(~self.val_surf).squeeze(-1)


def _sample(t: torch.Tensor, count: int) -> torch.Tensor:
    return t[torch.randint(0, t.numel(), (count,), device=t.device)]


@torch.no_grad()
def validate(model: NeuralSDF, scenes: list[SceneTensors], cfg: TrainConfig) -> dict:
    model.eval()
    device = next(model.parameters()).device
    sums = {"sdf": 0.0, "sdf_band": 0.0, "thickness": 0.0, "thickness_rel": 0.0,
            "medial": 0.0, "overhang": 0.0, "material_ok": 0, "material_n": 0,
            "n_sdf": 0, "n_band": 0, "n_attr": 0, "n_medial": 0, "n_overhang": 0}
    for si, scene in enumerate(scenes):
        idx = torch.nonzero(scene.val_vol).squeeze(-1)
        if idx.numel() == 0:
            continue
        idx = idx[: cfg.val_points]
        x = scene.vol_x[idx]
        f_gt = scene.vol_f[idx]
        pred = model(torch.full((x.shape[0],), si, dtype=torch.long, device=device), x)
        err = (pred["sdf"] - f_gt).abs() * scene.scale
        sums["sdf"] += err.sum().item()
        sums["n_sdf"] += err.numel()
        band = f_gt.abs() < 0.05
        if band.any():
            sums["sdf_band"] += err[band].sum().item()
            sums["n_band"] += int(band.sum().item())

        sidx = torch.nonzero(scene.val_surf).squeeze(-1)
        sidx = sidx[: cfg.val_points]
        if sidx.numel() == 0:
            continue
        xs = scene.surf_x[sidx]
        ps = model(torch.full((xs.shape[0],), si, dtype=torch.long, device=device), xs)
        tmask = scene.thickness_mask[sidx]
        if tmask.any():
            t_err = (ps["thickness"][tmask] - scene.thickness[sidx][tmask]).abs() * scene.scale
            t_rel = t_err / (scene.thickness[sidx][tmask] * scene.scale).clamp_min(1e-6)
            sums["thickness"] += t_err.sum().item()
            sums["thickness_rel"] += t_rel.sum().item()
            sums["n_attr"] += int(tmask.sum().item())
        mmask = scene.medial_mask[sidx]
        if mmask.any():
            sums["medial"] += ((ps["medial"][mmask] - scene.medial[sidx][mmask]).abs()
                               * scene.scale).sum().item()
            sums["n_medial"] += int(mmask.sum().item())
        omask = scene.overhang_mask[sidx]
        if omask.any():
            ang_p = overhang_degrees(ps["overhang_cos"][omask])
            ang_g = overhang_degrees(scene.overhang_cos[sidx][omask])
            sums["overhang"] += (ang_p - ang_g).abs().sum().item()
            sums["n_overhang"] += int(omask.sum().item())
        mat_mask = scene.material_mask[sidx]
        if mat_mask.any():
            logits = ps["material_logits"][mat_mask]
            gt = scene.material[sidx][mat_mask]
            sums["material_ok"] += (logits.argmax(-1) == gt).sum().item()
            sums["material_n"] += int(mat_mask.sum().item())
    model.train()
    return {
        "sdf_mae": sums["sdf"] / max(1, sums["n_sdf"]),
        "sdf_mae_band": sums["sdf_band"] / max(1, sums["n_band"]),
        "thickness_mae": sums["thickness"] / max(1, sums["n_attr"]),
        "thickness_rel": 100.0 * sums["thickness_rel"] / max(1, sums["n_attr"]),
        "medial_mae": sums["medial"] / max(1, sums["n_medial"]),
        "overhang_mae": sums["overhang"] / max(1, sums["n_overhang"]),
        "material_acc": 100.0 * sums["material_ok"] / max(1, sums["material_n"]),
    }


def train(scenes: list[SceneData], out_dir: Path, model_cfg: ModelConfig,
          train_cfg: TrainConfig, log=print) -> tuple[dict, NeuralSDF]:
    out_dir.mkdir(parents=True, exist_ok=True)
    torch.manual_seed(train_cfg.seed)
    np.random.seed(train_cfg.seed)
    random.seed(train_cfg.seed)
    device = torch.device(train_cfg.device)
    log(f"device: {device} ({torch.cuda.get_device_name(0) if device.type == 'cuda' else 'cpu'})")

    data = [SceneTensors(s, device) for s in scenes]
    model = NeuralSDF(len(scenes), model_cfg).to(device)
    shared = [p for n, p in model.named_parameters() if not n.startswith("latents.")]
    opt = torch.optim.Adam([
        {"params": shared, "lr": train_cfg.lr, "weight_decay": 1e-6},
        {"params": model.latents.parameters(), "lr": train_cfg.latent_lr,
         "weight_decay": train_cfg.latent_weight_decay},
    ])
    sched = torch.optim.lr_scheduler.CosineAnnealingLR(
        opt, T_max=max(1, train_cfg.steps), eta_min=train_cfg.lr * 0.1)

    log(f"model: {count_parameters(model):,} parameters, {len(scenes)} latents")
    history: list[dict] = []
    t0 = time.time()
    running = {"sdf": 0.0, "thickness": 0.0, "overhang": 0.0, "material": 0.0, "n": 0}

    for step in range(1, train_cfg.steps + 1):
        choose = torch.randint(0, len(scenes), (train_cfg.scenes_per_step,)).tolist()
        per_scene_sdf = max(1, train_cfg.batch_sdf // len(choose))
        per_scene_surf = max(1, train_cfg.batch_surf // len(choose))

        xs, fs, ids = [], [], []
        for si in choose:
            d = data[si]
            idx = _sample(d.train_vol_idx, per_scene_sdf)
            xs.append(d.vol_x[idx])
            fs.append(d.vol_f[idx])
            ids.append(torch.full((idx.numel(),), si, dtype=torch.long, device=device))
        x = torch.cat(xs)
        f_gt = torch.cat(fs)
        scene_idx = torch.cat(ids)

        xs, ids = [], []
        attr = []
        for si in choose:
            d = data[si]
            idx = _sample(d.train_surf_idx, per_scene_surf)
            xs.append(d.surf_x[idx])
            ids.append(torch.full((idx.numel(),), si, dtype=torch.long, device=device))
            attr.append((d, idx))
        xs = torch.cat(xs)
        s_idx = torch.cat(ids)

        out = model(scene_idx, x)
        loss_sdf = clamped_l1(out["sdf"], f_gt, train_cfg.sdf_delta)
        # Keep the raw field on the correct side of zero everywhere, not only in the band.
        # Without this the far field is free to flip sign and marching cubes grows spurious
        # sheets inside the solid.
        loss_sign = torch.relu(train_cfg.sign_margin - torch.sign(f_gt) * out["sdf"]).mean()

        out_s = model(s_idx, xs)
        loss_th = loss_md = loss_oh = loss_mat = torch.zeros((), device=device)
        # Attribute losses: gather the per-scene targets alongside the concatenated batch.
        th_gt, th_mask, md_gt, md_mask, oh_gt, oh_mask, mat_gt, mat_mask = [], [], [], [], [], [], [], []
        for d, idx in attr:
            th_gt.append(d.thickness[idx]); th_mask.append(d.thickness_mask[idx])
            md_gt.append(d.medial[idx]); md_mask.append(d.medial_mask[idx])
            oh_gt.append(d.overhang_cos[idx]); oh_mask.append(d.overhang_mask[idx])
            mat_gt.append(d.material[idx]); mat_mask.append(d.material_mask[idx])
        th_gt, th_mask = torch.cat(th_gt), torch.cat(th_mask)
        md_gt, md_mask = torch.cat(md_gt), torch.cat(md_mask)
        oh_gt, oh_mask = torch.cat(oh_gt), torch.cat(oh_mask)
        mat_gt, mat_mask = torch.cat(mat_gt), torch.cat(mat_mask)
        if th_mask.any():
            loss_th = (out_s["thickness"][th_mask] - th_gt[th_mask]).abs().mean()
        if md_mask.any():
            loss_md = (out_s["medial"][md_mask] - md_gt[md_mask]).abs().mean()
        if oh_mask.any():
            loss_oh = (out_s["overhang_cos"][oh_mask] - oh_gt[oh_mask]).abs().mean()
        if mat_mask.any():
            loss_mat = nn.functional.cross_entropy(out_s["material_logits"][mat_mask],
                                                   mat_gt[mat_mask])

        loss = (train_cfg.w_sdf * loss_sdf + train_cfg.w_sign * loss_sign
                + train_cfg.w_thickness * loss_th
                + train_cfg.w_medial * loss_md + train_cfg.w_overhang * loss_oh
                + train_cfg.w_material * loss_mat)

        opt.zero_grad(set_to_none=True)
        loss.backward()
        opt.step()
        sched.step()

        running["sdf"] += loss_sdf.item()
        running["thickness"] += loss_th.item()
        running["overhang"] += loss_oh.item()
        running["material"] += loss_mat.item()
        running["n"] += 1

        if step % 100 == 0:
            n = running["n"]
            log(f"step {step:5d}  loss {loss.item():.4f}  sdf {running['sdf'] / n:.4f}  "
                f"t {running['thickness'] / n:.4f}  oh {running['overhang'] / n:.4f}  "
                f"mat {running['material'] / n:.4f}  lr {sched.get_last_lr()[0]:.1e}  "
                f"{time.time() - t0:.0f}s")
            running = {"sdf": 0.0, "thickness": 0.0, "overhang": 0.0, "material": 0.0, "n": 0}

        if step % train_cfg.val_every == 0 or step == train_cfg.steps:
            m = validate(model, data, train_cfg)
            m["step"] = step
            history.append(m)
            log(f"  val  sdf {m['sdf_mae']:.5f} (band {m['sdf_mae_band']:.5f})  "
                f"thickness {m['thickness_mae']:.5f} ({m['thickness_rel']:.2f}%)  "
                f"overhang {m['overhang_mae']:.2f} deg  material {m['material_acc']:.1f}%")

    ckpt = {
        "format": "printsdf-neural-sdf/1",
        "model_config": asdict(model_cfg),
        "train_config": asdict(train_cfg),
        "scenes": [{"name": s.name, "family": s.family, "label": s.label,
                    "center": np.asarray(s.center).tolist(), "scale": s.scale,
                    "num_volume": s.num_volume, "num_surface": s.num_surface}
                   for s in scenes],
        "history": history,
        "state_dict": model.state_dict(),
    }
    torch.save(ckpt, out_dir / "model.pt")
    (out_dir / "history.json").write_text(json.dumps(history, indent=2), encoding="utf-8")
    (out_dir / "train_config.json").write_text(
        json.dumps({"model": asdict(model_cfg), "train": asdict(train_cfg),
                    "scenes": ckpt["scenes"]}, indent=2), encoding="utf-8")
    log(f"saved {out_dir / 'model.pt'} ({time.time() - t0:.0f}s)")
    return ckpt, model


def load_model(ckpt_path: Path, device: str = "cpu") -> tuple[NeuralSDF, dict]:
    ckpt = torch.load(ckpt_path, map_location=device, weights_only=False)
    model = NeuralSDF(len(ckpt["scenes"]), ModelConfig(**ckpt["model_config"]))
    model.load_state_dict(ckpt["state_dict"])
    model.to(device).eval()
    return model, ckpt
