# SDF interface contract (draft, frozen at end of W1)

Everything downstream — GPU code generation, manufacturability analysis, export, the
evaluation harness — depends on these five functions. Change them only by agreement in the
group chat, and update this file in the same commit.

## Semantics

| Function | Meaning | Invariant |
|---|---|---|
| `float eval(const Vec3& p)` | signed distance from `p` to the surface | negative inside, `0` on the surface, positive outside; **conservative** (never larger than the true distance) |
| `Vec3 grad(const Vec3& p)` | gradient of the field | points outward; for exact fields `|grad| == 1`; may be zero on the medial axis |
| `float lipschitz()` | bound `K >= 1` | `|f(p) - f(q)| <= K * |p - q|` for all `p, q` |
| `Aabb aabb()` | conservative bounding box | contains every point with `f == 0` |
| `void write_json(std::ostream&)` | serialisation | schema below |

Derived helpers:

```cpp
Vec3  SdfNode::normal(p)      // normalize(grad(p))
float SdfNode::eval_scaled(p) // eval(p) / lipschitz()  <-- the safe marching step
```

**Why `eval_scaled`:** sphere tracing advances by "the distance to the nearest surface". That
is only safe if the field is a true distance (`K == 1`). Warps (twist, repeat, displacement) and
approximate primitives break that, so the bound must be divided out. Using `eval()` directly
on a warped field overshoots the surface and produces holes in the render.

## Attribute sampling (additive)

`eval` remains the distance contract. `sample(p)` returns the same distance plus an ownership
label for the nearest tagged object; it is additive and does not change any existing function.

| Field | Meaning |
|---|---|
| `distance` | identical to `eval(p)` |
| `material` | id of the nearest tagged object, `-1` when untagged or tied |
| `source` | id of the tagged subtree that produced the distance, `-1` when untagged |

Rules:

- `AttributeTag(child, material, source)` stamps its whole subtree; the outermost tag wins.
- Union / intersection return the child that wins the min / max; an exact tie clears both ids.
- Subtraction gives cut faces the cutter's ids; an untagged cutter falls back to the solid.
- Smooth union / smooth subtraction keep the nearer side's ids while the distance stays
  `smin` / `smax`.
- Transforms pass ids through; `Inflate` keeps the base ids because its brush is a tool.

The default implementation is `{eval(p), -1, -1}`. `sample` is deliberately gradient-free so
one sample costs the same as one eval; call `grad` separately when a normal is needed.

## Model analysis (additive)

The analysis layer is built entirely on top of the five frozen functions; it adds no virtual
methods and changes no existing signature. New headers (all in `include/printsdf/`):

- `analysis.h` — `analyse_surface()` returns per-point `SurfaceAttributes` (normal, ownership
  via `sample`, wall thickness in three calibres, coverage/status, overhang).
- `report.h` — `make_mesh_report()` / `write_mesh_report()`: closed-ness, hole-loop count,
  components, volume, area, bounds, and an `exportable` verdict for P5.
- `feature_histogram.h` — `sample_feature_histogram()`: body-domain `2|f|` distribution +
  `feature_fraction_below()`, for P4.
- `opening.h` — `opening_volume()` (grid-exact morphological opening via a 3-D distance
  transform) + `write_opening_sweep()`: the repair-radius budget for P4.
- `heatmap.h` — `evaluate_mesh_heatmap()`: colours the mesh for P2's GPU path.

Full field-by-field semantics, units, and the P2/P4/P5 handoff are in
`docs/analysis_fields.md`. Defaults: build direction `+Y`, `unit_to_mm = 1.0`; the three
thickness calibres (`normal_exit`, `min_exit`, `medial_2f`) must never be conflated.

## Composition rules

| Operator | Field | Lipschitz bound |
|---|---|---|
| union | `min(fA, fB)` | `max(KA, KB)` |
| intersection | `max(fA, fB)` | `max(KA, KB)` |
| subtraction (`A - B`) | `max(fA, -fB)` | `max(KA, KB)` |
| smooth union | quadratic `smin(fA, fB, k)` | `max(KA, KB)` — `smin <= min`, so still conservative |
| affine transform | `f(M^-1 (p - t))` | `K * opnorm(M^-1)` |
| twist / bend | warped domain | `K * (1 + |dtheta/ds| * R)` (implemented in W2) |

## JSON schema (version 1)

```json
{ "version": 1, "name": "s03_smooth_union",
  "root": { "type": "smooth_union", "k": 0.18,
            "a": { "type": "sphere", "radius": 0.5 },
            "b": { "type": "box", "half": [0.45, 0.12, 0.45] } } }
```

Node types: `sphere {radius}`, `box {half:[x,y,z]}`, `plane {normal:[x,y,z], offset}`,
`union {children:[...]}`, `intersection {children:[...]}`, `subtraction {a,b}`,
`smooth_union {k,a,b}`.

## Test obligations

A new primitive or operator is not done until `tests/test_core.cpp` contains:

1. an analytic distance check at three or more points (centre, surface, outside),
2. a gradient check against finite differences,
3. a Lipschitz check on a sampled pair of points,
4. an AABB containment check on surface samples.
