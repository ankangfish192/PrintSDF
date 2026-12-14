# Painter tools: view-space brush, clay profiles, X symmetry

Three additions on top of the P1 stroke system. Figure: [painter-tools.png](painter-tools.png)
(re-render with `printsdf_cli painter-demo painter_ 96`).

## B. View-space brush (key `V`)

A brush normally follows the **surface normal** (3D sculpting). In view space the cross-section is
defined on the **screen**: the stroke keeps a constant depth along the camera axis, so it reads as a
decal / relief stroke instead of a lump that wraps around the surface.

```
surface space : sweep oriented by the hit normal n
view space    : sweep oriented by the camera basis (u, v, w), captured when the stroke starts
```

Implementation:

- `Stroke` carries `space` plus the captured camera basis `view_u / view_v / view_w` (JSON v5).
- `kPill` in view space is a **2D round footprint extruded along the view axis**:
  `SmoothIntersection(Capsule(a, b, r), Slab(view_w, depth ± 0.45 r), k = 0.2 r)`.
  The smooth intersection rounds the rim; a hard slab cut left one non-manifold edge at the rim.
- Box / plate / rod in view space use segment boxes oriented by the camera axis instead of the normal.

## Clay profiles (key `4`, five feels)

`Inflate` now takes a radial profile. All profiles are **C1 at the crest** (`w'(0) = w'(1) = 0`):
a sharp crest puts two surface sheets in one voxel and the dual-grid mesher cannot represent it
(that showed up as non-watertight meshes when the first profiles were linear / cubic spikes).

| key order | style | weight `w(t)`, `t = |brush(p)| / falloff` | shape |
|---|---|---|---|
| 1 | boolean | – (smooth union) | welded tube |
| 2 | clay | `(1 - t²)²` | medium rounded pile |
| 3 | clay-dome | `(1 - t²)^1.5` | broad rounded pile |
| 4 | clay-plateau | `1` for `t <= 0.35`, then a smoothstep skirt | flat-topped pile |
| 5 | clay-spike | `(1 - t²)³` | narrow, concentrated pile |

Measured pile volumes on the same plaque (96³): boolean 0.5681, clay 0.5739, dome 0.5746,
plateau 0.5765, spike 0.5767 — pairwise distinct, all watertight.

## X symmetry (key `M`)

`mirror_x(stroke)` flips `x` on every path point and normal (and on the captured camera basis),
so a single drag commits **two objects**: the stroke and its mirror. Undo treats them as one step
(the whole `SceneParams` snapshot). The flag is stored in the scene JSON (`"symmetry": 1`), so a
reloaded scene keeps mirrored editing.

Selftest checks the result is symmetric: bbox `|min.x + max.x| < 0.02`, both halves watertight.

## Verification

```
printsdf_tests.exe                     -> 136 checks, 0 failures
printsdf_cli selftest                  -> "view-space brush, clay profiles, X symmetry" all ok, PASS
printsdf_cli painter-demo painter_ 96  -> view_space / profiles / symmetry images, all watertight, PASS
```

Key checks in the selftest: slab distance is exact; all four profiles raise the Lipschitz bound and
their pile heights differ (plateau > dome > clay); view-space pill is watertight and differs from
the surface-space sweep; five styles are pairwise distinct; `mirror_x` flips x but keeps y; the
mirrored pair is watertight and symmetric.

## Still open

- silhouette-adaptive decal depth (currently constant per stroke)
- symmetry planes other than x = 0 (Y / Z / radial)
- per-stroke profile strength curve (currently one profile per stroke)
