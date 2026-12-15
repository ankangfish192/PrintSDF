"""Report figures for part 2 (matplotlib, no display needed)."""

from __future__ import annotations

from pathlib import Path

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
import numpy as np


def training_curves(history: list[dict], path: Path) -> None:
    steps = [h["step"] for h in history]
    fig, axes = plt.subplots(1, 3, figsize=(13, 3.6))
    axes[0].plot(steps, [h["sdf_mae_band"] for h in history], marker="o")
    axes[0].set_title("SDF error in the surface band")
    axes[0].set_xlabel("step")
    axes[0].set_ylabel("MAE (model units)")
    axes[1].plot(steps, [h["thickness_rel"] for h in history], marker="o", color="tab:orange")
    axes[1].set_title("Wall-thickness error")
    axes[1].set_xlabel("step")
    axes[1].set_ylabel("mean relative error (%)")
    axes[2].plot(steps, [h["overhang_mae"] for h in history], marker="o", color="tab:green")
    axes[2].set_title("Overhang angle error")
    axes[2].set_xlabel("step")
    axes[2].set_ylabel("MAE (degrees)")
    for ax in axes:
        ax.grid(alpha=0.3)
    fig.tight_layout()
    fig.savefig(path, dpi=150)
    plt.close(fig)


def heatmap_comparison(scenes, preds, names: list[str], path: Path) -> None:
    """Ground-truth vs predicted thickness on the same surface points, top view."""
    chosen = [s for s in scenes if s.name in names]
    if not chosen:
        return
    fig, axes = plt.subplots(len(chosen), 2, figsize=(9, 4.2 * len(chosen)), squeeze=False)
    for row, scene in enumerate(chosen):
        si = next(j for j, s in enumerate(scenes) if s is scene)
        gt = scene.thickness * scene.scale
        pred = preds[si]["thickness"]
        vmin, vmax = np.percentile(gt, 5), np.percentile(gt, 95)
        for col, (values, title) in enumerate([(gt, "ground truth (part 1 probe)"),
                                               (pred, "neural prediction")]):
            ax = axes[row][col]
            order = np.argsort(scene.surf_x[:, 1])  # paint top points last
            sc = ax.scatter(scene.surf_x[order, 0], scene.surf_x[order, 2],
                            c=values[order], s=1.5, cmap="turbo", vmin=vmin, vmax=vmax)
            ax.set_aspect("equal")
            ax.set_title(f"{scene.name}: {title}", fontsize=9)
            ax.set_xlim(-1.05, 1.05)
            ax.set_ylim(-1.05, 1.05)
            ax.set_xlabel("x"), ax.set_ylabel("z")
            fig.colorbar(sc, ax=ax, fraction=0.046, pad=0.03, label="thickness")
    fig.tight_layout()
    fig.savefig(path, dpi=150)
    plt.close(fig)


def latent_map(latents: np.ndarray, scenes, path: Path) -> None:
    from sklearn.decomposition import PCA

    xy = PCA(n_components=2, random_state=0).fit_transform(latents)
    families = sorted({s.family for s in scenes})
    cmap = plt.get_cmap("tab10")
    fig, ax = plt.subplots(figsize=(6.4, 5.2))
    for i, fam in enumerate(families):
        idx = [j for j, s in enumerate(scenes) if s.family == fam]
        ax.scatter(xy[idx, 0], xy[idx, 1], label=fam, s=40, color=cmap(i % 10))
    for j, s in enumerate(scenes):
        ax.annotate(s.name, xy[j], fontsize=6, alpha=0.75)
    ax.set_title("Learned scene latents (PCA of 32-D codes)")
    ax.legend(fontsize=8)
    ax.grid(alpha=0.3)
    fig.tight_layout()
    fig.savefig(path, dpi=150)
    plt.close(fig)


def reconstruction(scenes, meshes: dict[str, tuple[np.ndarray, np.ndarray]], path: Path,
                   names: list[str]) -> None:
    """Side-by-side 3D views: analytic surface nets vs marching cubes on the neural field."""
    chosen = [n for n in names if n in meshes]
    if not chosen:
        return
    fig = plt.figure(figsize=(4.2 * len(chosen), 4.2))
    for col, name in enumerate(chosen):
        verts, faces = meshes[name]
        ax = fig.add_subplot(1, len(chosen), col + 1, projection="3d")
        ax.plot_trisurf(verts[:, 0], verts[:, 2], verts[:, 1], triangles=faces,
                        color="#6fa8dc", linewidth=0.1, alpha=1.0)
        ax.set_title(name, fontsize=9)
        ax.view_init(elev=20, azim=-60)
        ax.set_box_aspect((1, 1, 1))
        ax.set_axis_off()
    fig.tight_layout()
    fig.savefig(path, dpi=150)
    plt.close(fig)
