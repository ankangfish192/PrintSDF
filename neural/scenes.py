"""Scene catalogue for the part-2 neural SDF dataset.

Part 1 records, for one scene, a surface table (distance + material/source + normals +
thickness + overhang + feature radius) and a signed-distance volume table.  This module defines
*which* scenes to record: the six showcase presets, parametric variants of the custom base
(union / smooth union / cavity / sphere), and four sculpted scenes with real material tags.

Everything is deterministic: the catalogue is generated from fixed seeds, and the CLI records
with a fixed sample seed, so regenerating the dataset reproduces the same numbers.
"""

from __future__ import annotations

import json
import math
import random
from dataclasses import dataclass
from pathlib import Path


@dataclass(frozen=True)
class SceneSpec:
    name: str          # dataset stem, e.g. "p4_cup"
    arg: str           # CLI scene argument: "4" for a preset, or a JSON path
    family: str        # preset | union | cavity | sphere | stroke
    label: str         # human-readable description for reports


def _scene_json(preset: int, mode: int, sphere_radius: float, box_half: float,
                box_height: float, blend_k: float, strokes: list[dict] | None = None) -> dict:
    return {
        "version": 4,
        "name": "neural dataset scene",
        "preset": preset,
        "mode": mode,
        "sphere_radius": round(sphere_radius, 4),
        "box_half": round(box_half, 4),
        "box_height": round(box_height, 4),
        "blend_k": round(blend_k, 4),
        "symmetry": 0,
        "strokes": strokes or [],
    }


def _arc(center, normal, radius, span_deg, points, start_deg=0.0):
    """A small arc of points on a circle around `center` in the plane orthogonal to `normal`."""
    nx, ny, nz = normal
    # Orthonormal basis for the plane.
    if abs(ny) < 0.9:
        t = (nz, 0.0, -nx)
    else:
        t = (1.0, 0.0, 0.0)
    tl = math.sqrt(sum(v * v for v in t)) or 1.0
    t = (t[0] / tl, t[1] / tl, t[2] / tl)
    b = (ny * t[2] - nz * t[1], nz * t[0] - nx * t[2], nx * t[1] - ny * t[0])
    out = []
    for i in range(points):
        a = math.radians(start_deg + span_deg * i / (points - 1))
        out.append([
            round(center[0] + radius * (math.cos(a) * t[0] + math.sin(a) * b[0]), 4),
            round(center[1] + radius * (math.cos(a) * t[1] + math.sin(a) * b[1]), 4),
            round(center[2] + radius * (math.cos(a) * t[2] + math.sin(a) * b[2]), 4),
        ])
    return out


def _stroke(kind: int, path: list[list[float]], radius: float, shape: int = 0,
            blend: float = 0.05) -> dict:
    return {"kind": kind, "shape": shape, "style": 0, "radius": radius, "blend": blend,
            "path": path}


def build_catalogue(scene_dir: Path) -> list[SceneSpec]:
    """Writes the variant JSON files and returns the ordered scene list."""
    scene_dir.mkdir(parents=True, exist_ok=True)
    specs: list[SceneSpec] = []

    presets = [
        (1, "p1_sphere", "preset 1: sphere"),
        (2, "p2_box", "preset 2: box"),
        (3, "p3_dumbbell", "preset 3: dumbbell"),
        (4, "p4_cup", "preset 4: cup"),
        (5, "p5_shell", "preset 5: thin shell (cut)"),
        (6, "p6_bridge", "preset 6: bridge"),
    ]
    for preset, name, label in presets:
        specs.append(SceneSpec(name=name, arg=str(preset), family="preset", label=label))

    rng = random.Random(11)
    # Parametric families chosen so every variant is a closed solid with a non-trivial field.
    plan = [
        # (mode, count, family)
        (0, 5, "union"),
        (1, 5, "union"),
        (2, 4, "cavity"),
        (3, 4, "sphere"),
    ]
    index = 0
    for mode, count, family in plan:
        for _ in range(count):
            index += 1
            if mode == 2:
                box_half = rng.uniform(0.45, 0.75)
                box_height = rng.uniform(0.45, 0.75)
                sphere_radius = min(box_half, box_height) - rng.uniform(0.10, 0.22)
            elif mode == 3:
                box_half, box_height = 0.5, 0.35
                sphere_radius = rng.uniform(0.30, 0.72)
            else:
                box_half = rng.uniform(0.28, 0.72)
                box_height = rng.uniform(0.10, 0.55)
                sphere_radius = rng.uniform(0.28, 0.66)
            blend_k = rng.uniform(0.02, 0.28) if mode == 1 else 0.05
            name = f"v{index:02d}_{family}"
            path = scene_dir / f"{name}.json"
            path.write_text(json.dumps(
                _scene_json(0, mode, sphere_radius, box_half, box_height, blend_k), indent=2),
                encoding="utf-8")
            specs.append(SceneSpec(name=name, arg=str(path), family=family,
                                   label=f"custom mode {mode}, r={sphere_radius:.2f}, "
                                         f"box={box_half:.2f}/{box_height:.2f}, k={blend_k:.2f}"))

    # Sculpted scenes: real material ids (>0) come from the boolean strokes.
    sculpted = [
        ("s1_sphere_add", 1, [_stroke(0, _arc((0, 0, 0), (0, 0, 1), 0.50, 150, 9, 20), 0.12)]),
        ("s2_sphere_carve", 1, [_stroke(1, _arc((0, 0, 0), (0, 0, 1), 0.58, 140, 9, 420), 0.10)]),
        ("s3_box_add", 2, [_stroke(0, [[-0.45, 0.35, 0.0], [-0.15, 0.35, 0.0], [0.15, 0.35, 0.0],
                                        [0.45, 0.35, 0.0]], 0.11)]),
        ("s4_cup_carve", 4, [
            _stroke(1, _arc((0, 0.10, 0), (0, 1, 0), 0.52, 120, 8, 200), 0.09),
            _stroke(0, _arc((0, 0.10, 0), (0, 1, 0), 0.50, 80, 6, 60), 0.10),
        ]),
    ]
    for name, preset, strokes in sculpted:
        path = scene_dir / f"{name}.json"
        path.write_text(json.dumps(
            _scene_json(preset, 1, 0.52, 0.70, 0.16, 0.20, strokes), indent=2),
            encoding="utf-8")
        specs.append(SceneSpec(name=name, arg=str(path), family="stroke",
                               label=f"preset {preset} + {len(strokes)} boolean stroke(s)"))

    return specs


def catalogue_summary(specs: list[SceneSpec]) -> str:
    lines = [f"{len(specs)} scenes:"]
    for spec in specs:
        lines.append(f"  {spec.name:16s} {spec.family:7s} {spec.label}")
    return "\n".join(lines)
