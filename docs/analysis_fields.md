# Analysis outputs — field reference & handoff (PR1–PR3)

This document records every number the analysis layer emits, what it means, its units, and
which downstream work package consumes it. It is the contract for P2 (GPU heatmap),
P4 (opening / repair), and P5 (export validation). Nothing here changes the frozen
`eval / grad / lipschitz / aabb / write_json` interface — see `interface.md`.

## Units and global conventions

- All distances are in **model units** unless a `_mm` column is present.
- `unit_to_mm` (default `1.0`) converts model units to millimetres in reporting only; the
  raw fields stay in model units so callers can pick their own scale.
- Print / build direction defaults to **+Y**. `overhang_deg = acos(dot(normal, +Y))`:
  `0°` = facing up, `90°` = vertical, `180°` = facing down.
- **Thickness has three non-interchangeable calibres.** Never mix them in one number:
  - `normal_exit` — first exit along the inner normal ("how thick is the wall here").
  - `min_exit` — smallest first-exit thickness over several directions.
  - `medial_2f` — `2 * max|f|` along the ray = conservative local feature diameter.
- `unknown` is a first-class value: a vertex/region is reported as unknown when the probe
  could not resolve it (`status != ok`), never silently zeroed.

## 1. Surface attributes & heatmap (PR1 + PR2)

CLI: `printsdf_cli probe x y z [preset]`, `printsdf_cli heatmap <prefix> [preset] [res] [metric] [thin]`

### Per-vertex CSV (`<prefix>.csv`)

| Column | Meaning |
|---|---|
| `vertex` | index into the exported mesh |
| `x y z` | vertex position (model units) |
| `distance` | `eval(p)` on the surface (≈ 0) |
| `material` / `source` | owning tagged object / subtree, `-1` if untied/untagged |
| `nx ny nz` | outward normal |
| `normal_exit` | wall thickness along the inner normal (model units) |
| `normal_resolved` | 0/1 — did the normal ray resolve |
| `min_exit` | smallest thickness over `thickness_directions` |
| `medial_2f` | `2 * max|f|` along the ray (feature diameter) |
| `tested` / `resolved` / `coverage` | directions tried / resolved / ratio |
| `status` | `ok` / `ambiguous` / `noexit` / `maxsteps` |
| `overhang_deg` | angle to build direction |
| `overhang_candidate` | 0/1 — true when `overhang_deg > 90 + threshold` |
| `feature_radius` | `min(normal_exit, medial_2f) / 2` — the largest ball that fits locally |
| `value` / `value_mm` | the metric value plotted (model units / mm) |
| `known` | 0/1 — false when the metric could not be resolved |

### Mesh colour files

- `<prefix>.ply` — vertex colours (open in MeshLab / Blender).
- `<prefix>.obj` + `<prefix>.mtl` — per-face colours for viewers without vertex-colour support.
- `<prefix>.bmp` / `<prefix>.html` — quick 2D preview + colour bar.
- `<prefix>_summary.txt` — min / median / max, known/unknown counts, area below the thin
  threshold.

**P2 handoff:** read `<prefix>.csv` (one row per vertex, already coloured) and the
`<prefix>_summary.txt`. The heatmap writer lives in `src/render/heatmap.cpp`; GPU can reuse
the same `value` / `known` fields.

## 2. Export-ready mesh report (PR3-3)

CLI: `printsdf_cli report <prefix> [preset] [res]` → `<prefix>_report.txt` + `.json`

| Field | Meaning |
|---|---|
| `vertices` / `triangles` / `undirected_edges` | mesh counts |
| `boundary_edges` | edges used once → open boundary / holes |
| `boundary_loops` | connected rings of boundary edges = number of hole rings |
| `nonmanifold_edges` | edges shared by > 2 triangles |
| `components` | connected components |
| `volume` | signed volume (divergence theorem); ≥ 0 → outward normals |
| `surface_area` | sum of triangle areas |
| `bounds` | axis-aligned bounding box |
| `closed` | no boundary and no non-manifold edges |
| `orientation_ok` | `volume >= 0` |
| `exportable` | `closed && orientation_ok` — the P5 go/no-go flag |
| `issues[]` | human-readable blockers (empty when exportable) |

**P5 handoff:** gate export on `exportable`. If false, `issues` names the first problem.
`boundary_loops` tells you how many holes to patch before slicing.

## 3. Feature-size histogram (PR3-1)

CLI: `printsdf_cli histogram <prefix> [preset] [res] [max]` → `<prefix>_histogram.csv` + `.txt`

Samples `2 * |f(p)|` over every interior grid cell — the body-domain counterpart of the
surface `medial_2f` probe.

| Field | Meaning |
|---|---|
| `bin`, `feature_low`, `feature_high` | histogram bin edges (model units) |
| `count` / `volume_fraction` | interior samples in the bin / fraction of all interior samples |
| `inside_samples` / `total_samples` / `inside_fraction` | sampling statistics |
| `solid_volume` | `aabb_volume * inside_fraction` (Monte-Carlo volume estimate) |
| `min_feature` / `mean_feature` / `max_feature` | observed `2|f|` inside |
| `fraction below t` | `feature_fraction_below(hist, t)` — % of interior thinner than `2t` |

**P4 handoff:** the histogram answers "what fraction of the model is thinner than a feature
diameter `2t`". Use it together with the opening sweep (below) to choose a repair radius.

## 4. Opening-volume sweep (PR3-2)

CLI: `printsdf_cli opening <prefix> [preset] [res] [r r ...]` → `<prefix>_opening.csv` + `.txt`
(default radii: `0.05 0.10 0.15 0.20 0.30 0.50`).

Morphological opening by a ball of radius `r` (erode → dilate), sampled exactly on the grid
via a 3-D Euclidean distance transform. `opening ⊆ input` always.

| Field | Meaning |
|---|---|
| `radius` | structuring-element radius (model units) |
| `original_volume` | grid estimate of the solid volume |
| `opened_volume` | volume that survives the opening |
| `removed_volume` / `removed_fraction` | material lost = `original - opened`, and its fraction |
| `eroded_empty` | true when `r` is larger than every local feature → everything is removed |

Interpretation:
- Convex / thick solids lose ~0% for `r` below their smallest curvature radius.
- A wall thinner than `2r` is removed entirely (`eroded_empty`, `removed_fraction = 1`).
- Intermediate `r` removes only the features thinner than `2r`, leaving the rest.

**Sampling caveat:** `r` must be larger than the grid cell size to be resolvable. The cell
size is `aabb_span / resolution`; default `resolution 64` resolves `r >= ~0.02` for unit-sized
models. For finer features raise `resolution`.

**P4 handoff:** read `<prefix>_opening.csv`. The radius where `removed_fraction` crosses the
acceptable-loss budget is the largest safe repair / blending radius. `eroded_empty` warns that
a candidate radius would obliterate the part.

## 5. One-shot verification bundle (PR3-4)

CLI: `printsdf_cli bundle <prefix> [preset] [res]`

Runs (1) mesh report, (2) feature histogram, (3) opening sweep, (4) a `normal`-thickness
heatmap, and writes `<prefix>_bundle.txt` listing every produced file. Use this to regenerate
all deliverables for one model in a single command.

## Reproducibility

Every command is deterministic given the preset and resolution. The reference deliverables in
`verify/` were generated from `build_verify/cli.exe` compiled with
`zig c++ -O2 -std=c++17` (no external dependencies beyond the C++17 standard library).
Unit tests: `232 checks, 0 failures` as of PR3 completion.
