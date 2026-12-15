"""DeepSDF-style auto-decoder with manufacturability attribute heads.

The network represents one shape per latent code.  For a scene s and a point x (normalised to
the scene AABB) it predicts

  f(x)          signed distance (normalised by the scene half-extent)
  t(x)          directional wall thickness, `normal_exit` from part 1 (normalised)
  m(x)          2*max|f| medial estimate / local feature diameter (normalised)
  cos(phi(x))   overhang angle against +Y, as a cosine (smooth, no wrap at 180 deg)
  material(x)   owning object id (classification; -1 = ignore)

The attribute heads are only supervised where part 1 resolved the probe, which is why the
losses carry masks instead of treating "unknown" as zero.
"""

from __future__ import annotations

import math
from dataclasses import dataclass

import torch
from torch import nn


@dataclass
class ModelConfig:
    latent_dim: int = 32
    hidden: int = 256
    layers: int = 6
    material_classes: int = 32
    dropout: float = 0.0
    fourier: int = 4  # octaves of sin/cos positional encoding (0 = raw xyz)


class NeuralSDF(nn.Module):
    def __init__(self, num_scenes: int, cfg: ModelConfig):
        super().__init__()
        # Plain ints, not the dataclass: TorchScript refuses to script a module that keeps an
        # arbitrary Python object as an attribute.
        self.fourier = int(cfg.fourier)
        self.latents = nn.Embedding(num_scenes, cfg.latent_dim)
        nn.init.normal_(self.latents.weight, mean=0.0, std=0.01)

        encoded = 3 + (6 * cfg.fourier if cfg.fourier > 0 else 0)
        dims = [cfg.latent_dim + encoded] + [cfg.hidden] * cfg.layers
        blocks: list[nn.Module] = []
        for i in range(len(dims) - 1):
            blocks.append(nn.Linear(dims[i], dims[i + 1]))
            blocks.append(nn.SiLU())
        self.trunk = nn.Sequential(*blocks)

        self.head_sdf = nn.Linear(cfg.hidden, 1)
        self.head_thickness = nn.Linear(cfg.hidden, 1)
        self.head_medial = nn.Linear(cfg.hidden, 1)
        self.head_overhang = nn.Linear(cfg.hidden, 1)
        self.head_material = nn.Linear(cfg.hidden, cfg.material_classes)
        # Default (Kaiming) init: a 1e-4 output layer looks safe but starves the trunk of
        # gradient for the first few hundred steps, which is exactly the regime a 5k-step run
        # cannot afford.
        for head in (self.head_sdf, self.head_thickness, self.head_medial, self.head_overhang,
                     self.head_material):
            nn.init.constant_(head.bias, 0.0)

    def forward(self, scene_index: torch.Tensor, x: torch.Tensor) -> dict[str, torch.Tensor]:
        """scene_index: (B,) long | x: (B,3) normalised positions."""
        z = self.latents(scene_index)
        h = self.trunk(torch.cat([z, self.encode(x)], dim=-1))
        raw_t = self.head_thickness(h)
        raw_m = self.head_medial(h)
        return {
            "sdf": self.head_sdf(h).squeeze(-1),
            "thickness": nn.functional.softplus(raw_t).squeeze(-1),
            "medial": nn.functional.softplus(raw_m).squeeze(-1),
            "overhang_cos": torch.tanh(self.head_overhang(h)).squeeze(-1),
            "material_logits": self.head_material(h),
        }

    def encode(self, x: torch.Tensor) -> torch.Tensor:
        if self.fourier <= 0:
            return x
        feats = [x]
        for k in range(self.fourier):
            w = math.pi * (2.0 ** k)
            feats.append(torch.sin(w * x))
            feats.append(torch.cos(w * x))
        return torch.cat(feats, dim=-1)


def clamped_l1(pred: torch.Tensor, target: torch.Tensor, delta: float) -> torch.Tensor:
    """Smoothly clamped L1.

    DeepSDF clamps the *prediction* with a hard clamp, which has zero gradient outside the
    band.  With a mostly-empty AABB the bias then runs past +delta once and the field is stuck
    there (observed: every prediction ~0.27, i.e. a dead gradient).  A tanh saturation behaves
    like the hard clamp inside the band and keeps pulling a runaway prediction back.
    """
    pred_c = delta * torch.tanh(pred / delta)
    return torch.abs(pred_c - torch.clamp(target, -delta, delta)).mean()


def overhang_degrees(cos_value: torch.Tensor) -> torch.Tensor:
    return torch.rad2deg(torch.acos(torch.clamp(cos_value, -1.0, 1.0)))


def count_parameters(model: nn.Module) -> int:
    return sum(p.numel() for p in model.parameters())


def describe(cfg: ModelConfig, num_scenes: int) -> str:
    # Trunk parameters excluding the latent table.
    base = NeuralSDF(num_scenes, cfg)
    total = count_parameters(base)
    latent = num_scenes * cfg.latent_dim
    return (f"MLP {cfg.layers}x{cfg.hidden}, latent {cfg.latent_dim}/scene, "
            f"{num_scenes} scenes, {total - latent:,} shared + {latent:,} latent parameters "
            f"({(total - latent) * 4 / 1e6:.2f} MB fp32)")
