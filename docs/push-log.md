# Push log

Every push to <https://github.com/cici-lab/PrintSDF>, newest first. Maintained by hand so the
group can see *what* went up and *how it was verified*.

| # | When (UTC+8) | Commits | What was pushed | Verified by |
|---|---|---|---|---|
| 5 | 2026-12-14 17:35 | *(this commit)* | **Part 2 (neural SDF)**: `printsdf_cli dataset` recorder, `neural/` DeepSDF-style auto-decoder with thickness/medial/overhang/material heads, evaluation harness, TorchScript/ONNX export, 64^3 baked attribute volumes, predicted heatmap PLY, `docs/p2-neural-sdf.zh.md` + figures; fix `Inflate::sample` profile mismatch | tests 263/263, selftest PASS; band SDF MAE 0.00204, thickness 1.48%, overhang 1.15 deg, chamfer 0.0056, 28/28 watertight, STL->`validate` 3/3 PASS, TorchScript/ONNX reload diff 0 / 8.8e-5 |
| 4 | 2026-12-03 13:20 | *(this commit)* | **export validation**: `printsdf_cli validate` (independent OBJ/STL re-read: welding, boundary/non-manifold/degenerate/Euler/winding checks, scale hint), `scripts/validate-with-trimesh.py`, `docs/export-validation.zh.md`, selftest export->re-read round trip | OBJ+STL PASS (135372 tris, volume 0.904491, Euler 2); trimesh PASS 2/2; negative tests: truncated STL and a missing face both FAIL |
| 3 | 2026-12-03 12:10 | *(this commit)* | **end-to-end demo**: `printsdf_cli story` (12 scripted steps), `docs/demo/story.mp4` (24 s, captioned), `storyboard.png`, saved `scene.json`, regeneration script + README section | `story: PASS`, export `closed yes, volume 0.9426, 132320 tris`; video 1280x960 / 24 s |
| 2b | 2026-12-03 10:40 | *(this commit)* | **B + profiles + symmetry**: view-space brush (`V`), pill decal, `Slab`/`SmoothIntersection`, five clay profiles (`4`), X symmetry (`M`), `painter-demo` + figure + docs | tests 136/136, selftest PASS, `painter-demo` PASS, MSVC + WSL green, CI run pending |
| 1b | 2026-12-03 09:05 | `f745d2c` | **CI fix 3/3**: added every missing standard include after an include audit (GCC 15 on ubuntu-latest no longer pulls `<cstdint>` transitively) | run #12: ubuntu + windows **green** |
| 1a | 2026-12-03 08:50 | `427821c` | CI diagnostics: build log tail is turned into a check annotation, so failures are readable without admin access | run #11: exposed the GCC 15 error |
| 1 | 2026-12-03 08:47 | `f027277` | **CI fix 1+2/3**: viewer target is Win32-only (Linux died on `windows.h`); `NOMINMAX` + macro-proof `(std::min)/(std::max)` in `vec3.h` (MSVC died on the `min`/`max` macros); selftest registered as a ctest case | MSVC green, Ubuntu still red (GCC 15) |
| 1 | 2026-12-02 22:05 | *(this commit)* `docs: usage guide + push log` | README usage guide (EN + 中文), `docs/push-log.md` | text only |
| 2 | 2026-12-02 21:55 | `0cce3c9` | `shape-plaque` / `feel-plaque` CLI commands, straight-stroke single-box sweep, `docs/brush-shapes.png/pdf` figure | `brush-shapes`, `shape-plaque`, `feel-plaque` all PASS |
| 3 | 2026-12-02 21:50 | `124bd47` | **A+C**: brush shapes (ball/box/plate/rod/cone), clay inflate feel, `Cylinder`/`RoundCone`/`Frame`/`Round`/`Inflate` nodes, keys `3`/`4` | `tests 112/112`, `selftest PASS`, 5 shapes watertight |
| 4 | 2026-12-02 19:52 | `a41e6dd` | research doc: why the brush was balls-only, the four axes real SDF tools vary | reference doc |
| 5 | 2026-12-02 12:15 | `b4f7dd1` | step-by-step sculpting tutorial (中文) + four-stage figure, `printsdf_cli stages` | `stages` renders 4 frames, all watertight |
| 6 | 2026-12-02 11:37 | `03eb535` | **P1**: continuous drag strokes (capsule chains), one drag = one stroke, brush cursor, undo/redo, JSON v3 paths, `stroke-sim` | `tests 87/87`, `stroke-sim` PASS (14 points, 1 object) |
| 7 | 2026-11-29 15:47 | `2dee3d9` | first sculpting layer (per-click stamps), brush-stroke JSON, `sculpt-demo` | `tests 78/78`, `sculpt-demo` PASS |
| 8 | 2026-11-29 09:33 | `402df98` | six showcase presets (keys 1-6), `Translate` node, `SmoothSubtraction` for the cup rim, component-count fix, `docs/presets-grid.png` | `selftest PASS` (6 presets watertight at 128^3) |
| 9 | 2026-11-28 21:29 | `5ea140f` | merge GitHub's initial commit into the project history | - |
| 10 | 2026-11-28 21:28 | `df8cae5` | **W1 runnable framework**: sculpt / look / save / export in one binary, Win32 viewer, CLI, tests, CI | `ctest` + `selftest` |
| 11 | 2026-11-27 13:34 | `6b66d5c`, `d3a0ee9`, `af3a159` | W0 scaffold: SDF core, CPU reference renderer, tests, docs, first rendered frame | `ctest` |

## How to check that a push landed

```bash
git fetch origin
git log --oneline -1 origin/main      # should show the newest commit above
git status                            # should be clean
```

On GitHub: <https://github.com/cici-lab/PrintSDF/commits/main>.

## Current state after push #1

- 65 tracked files, `main` branch, CI runs `cmake --build` + `ctest` on Ubuntu and Windows.
- Core Capabilities: SDF primitives (sphere, box, plane, capsule, cylinder, round cone) + CSG
  (union, intersection, subtraction, smooth union/subtraction) + transforms (translate, oriented
  frame) + round + clay inflate.
- Editing: continuous stroke sculpting with 5 brush cross-sections and 2 feels, undo/redo,
  scene save/load (JSON v4), 6 showcase presets.
- Output: dual-grid surface-nets mesh export to OBJ/STL with watertight/topology/volume report.
- Still open (W2): GPU backend, Marching Cubes exporter, wall-thickness / overhang heat map, repair.
