# PrintSDF

[![build-and-test](https://github.com/cici-lab/PrintSDF/actions/workflows/ci.yml/badge.svg)](https://github.com/cici-lab/PrintSDF/actions/workflows/ci.yml)

**A manufacturability-aware SDF modeling tool with in-domain defect detection and repair.**

CS440/SE440 Computer Graphics — Final Project (Option 2, difficulty ★★½).

PrintSDF turns a signed-distance-field (SDF) modeling session into something that can be
manufactured: it reports directional wall thickness, overhang candidates and feature-scale
loss *while the model is edited*, repairs thin walls and sharp tips **without leaving the
implicit representation**, and exports a triangle mesh whose closure and sliceability are
checked instead of assumed.

---

## Status - W1 (2026-11-23)

| Deliverable | State |
|---|---|
| Repository, build system, CI | done |
| SDF interface (`eval` / `grad` / `lipschitz` / `aabb` / `write_json`) | done, frozen |
| Primitives: sphere, box, plane (analytic distance and gradient) | done |
| CSG: union, intersection, subtraction, smooth union | done |
| **Interactive viewer** (Win32 window, threaded software sphere tracer) | **done** - see `docs/viewer-shot.png` |
| **Sculpting P1**: continuous drag strokes (capsule chains), brush cursor, Ctrl-invert, undo/redo | **done** |
| **Brush shapes (A)**: ball / box / plate / rod / cone sweeps, oriented by the surface normal | **done** |
| **Clay feel (C)**: inflate/deflate along the normal (smooth bulge instead of a welded blob) | **done** |
| **View-space brush (B)**: screen-space 2D footprint (`V`), decal / relief strokes | **done** - see `docs/painter-tools.png` |
| **Clay profiles**: boolean / clay / dome / plateau / spike (key `4`) | **done** |
| **X symmetry** (`M`): one stroke, mirrored across x = 0 | **done** |
| **Sculpt loop**: orbit/zoom + keys drive radius, box size, blend width, CSG mode | **done** |
| **Six showcase models** (keys 1-6, all rotatable / savable / exportable) | **done** - see `docs/presets-grid.png` |
| **Save / load** (`scene.json`, including which preset is active) | **done** |
| **Mesh export** (dual-grid surface nets -> OBJ + STL, watertight report) | **done** |
| CPU reference renderer + CLI (render / eval / save / load / export / selftest) | done |
| GPU backend (GLSL codegen) | W2 |
| Marching Cubes exporter (M4) | W2 - surface nets is the W1 stand-in |

![interactive viewer](docs/viewer-shot.png)

Sculpting (add / carve strokes): see `docs/w2-sculpt.md`.
![sculpting](docs/sculpt-after.png)

## Build

Requires CMake ≥ 3.20 and a C++17 compiler. No third-party dependencies for the core targets.

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

Windows (MinGW):

```powershell
cmake -B build -G Ninja -DCMAKE_CXX_COMPILER=g++
cmake --build build
ctest --test-dir build --output-on-failure
```

The interactive viewer is optional. It is plain Win32 + GDI on Windows (no GLFW, no ImGui, no
third-party download), so it builds offline:

```powershell
cmake -B build -DPRINTSDF_BUILD_VIEWER=ON
```

## Run

The quick start below builds the viewer and walks through using it. If it is already built, just
run `./build/printsdf_viewer` (Windows: `.\build\printsdf_viewer.exe`).

### Quick start: how to use this SDF tool (5 minutes)

`printsdf_viewer` is a self-contained sculpting tool: one window, one binary, no dependencies.

```powershell
cmake -B build -G Ninja -DCMAKE_CXX_COMPILER=g++ -DCMAKE_BUILD_TYPE=Release -DPRINTSDF_BUILD_VIEWER=ON
cmake --build build
.\build\printsdf_viewer.exe
```

**1. Pick a base.** The window opens in ORBIT mode. Press `1`..`6` to start from one of the six
showcase models (sphere, box, dumbbell, cup, thin shell, bridge), or `0` for the parametric base.

**2. Enter sculpt mode.** Press `Tab` (or hold `Space`). The first HUD line turns into
`SCULPT  Build(1)  shape ball(3)  feel boolean(4)  r 0.14`.

**3. Sculpt.** Hold the **left mouse button and drag across the model**. You are drawing a
*continuous stroke*: the HUD counts `drawing: N points` while you drag, and on release it says
`stroke committed: N points -> 1 object`. A dotted circle cursor means the ray missed the surface
(no stroke there); a solid circle means you will carve/add material right there.

**4. Change the brush.** `1` = build (add material), `2` = carve (remove), `3` = cycle the
cross-section (ball, box, plate, rod, cone), `4` = cycle the feel (boolean weld vs clay inflate),
`[` `]` = size, `,` `.` = softness. Hold `Ctrl` while drawing to invert the brush.

**5. Move around.** Right-drag (or middle-drag) orbits **without leaving sculpt mode**; the mouse
wheel zooms; arrow keys orbit; PageUp/PageDown zoom.

**6. Undo, save, export.** `Z` undo, `Ctrl+Y` redo, `X` clear all strokes, `S` save `scene.json`,
`O` reload it, `E` export `out.obj` + `out.stl` (the HUD reports triangles, `closed=yes` and the
volume). Drop `out.obj` into any mesh viewer and `out.stl` into a slicer.

### 如何使用（中文速查）

1. **启动**：双击 `build/printsdf_viewer.exe`（或命令行运行）。
2. **选底座**：`1`–`6` 六个示例模型，`0` 自定义底座。
3. **进雕刻**：按 `Tab`（或按住 `Space` 临时进入）。HUD 第一行变成 `SCULPT ...`。
4. **捏**：**按住左键在模型上拖动** = 一条连续笔画；拖动时 HUD 显示 `drawing: N points`，
   松手提示 `stroke committed: N points -> 1 object`。圆圈光标实线=会落在表面，虚线=没命中。
5. **换笔刷**：`1` 加料 / `2` 挖料 / `3` 换截面（球→方→扁→细条→锥）/ `4` 换手感（块状/黏土）；
   `[` `]` 改大小，`,` `.` 改软硬；按住 `Ctrl` 反向。
6. **转视角**：右键或中键拖动（雕刻模式下也能转），滚轮缩放，方向键微调。
7. **撤销/保存/导出**：`Z` 撤销、`Ctrl+Y` 重做、`X` 清空、`S` 存 `scene.json`、`O` 读回、
   `E` 导出 `out.obj` + `out.stl`（HUD 会报三角形数、`closed=yes`、体积）。
8. 详细图文教程：`docs/sculpt-tutorial.zh.md`；笔刷形状说明：`docs/sculpt-brush-shapes.zh.md`。

**Viewer controls**

Two modes: **ORBIT** (default) and **SCULPT** (`Tab`, or hold `Space`).

| Input | Action |
|---|---|
| `Tab` / hold `Space` | toggle / temporarily enter SCULPT |
| **left drag** | SCULPT: paint a continuous stroke (ORBIT: rotate) |
| **right / middle drag** | orbit, in either mode (so you can turn while sculpting) |
| `1` / `2` | SCULPT: Build brush / Carve brush (ORBIT: preset `1`) |
| `3` | SCULPT: cycle brush shape - ball, box, plate, rod, cone, pill |
| `4` | SCULPT: cycle feel - boolean, clay, clay-dome, clay-plateau, clay-spike |
| `V` | SCULPT: brush space - **surface** (follows the normal) or **view** (screen-space decal) |
| `M` | SCULPT: X symmetry - every committed stroke is mirrored across x = 0 |
| `Ctrl` (held) | invert the brush while painting |
| `[` / `]` | brush radius -/+ |
| `,` / `.` | stroke strength (blend width) -/+ |
| `Z` / `Ctrl+Y` | undo / redo (one drag = one undo step) |
| `X` | clear all strokes |
| `1`..`6` (ORBIT mode) | showcase presets; `0` = custom base |
| arrow keys | orbit; PageUp/PageDown zoom |
| `D` | debug stroke (9-point synthetic stroke, used by the test scripts) |
| `E` / `S` / `O` | export OBJ+STL / save scene.json / reload |
| `H` / `Esc` | help overlay / quit |

**Command line**

```bash
./build/printsdf_cli demo 800 600          # render the default scene to out.ppm
./build/printsdf_cli eval 0.6 0 0 sphere   # f, grad, K, safe step at a point
./build/printsdf_cli attrs 0.6 0 0 sphere  # f, material, source, grad, safe step
./build/printsdf_cli probe 0.6 0 0 sphere  # surface normal, thickness, coverage, overhang
./build/printsdf_cli heatmap verify/thin_shell 5 128 normal 0.06  # ply/obj/bmp/csv/html heatmap
./build/printsdf_cli report verify/bridge 6 96    # export-ready mesh report (txt + json)
./build/printsdf_cli histogram verify/cup 4 96    # 2|f| feature-size histogram (csv + txt)
./build/printsdf_cli opening verify/bridge 6 64   # opening-volume sweep vs repair radius
./build/printsdf_cli bundle verify/cup 4 96       # report + histogram + opening + heatmap in one go
./build/printsdf_cli export out.obj 64     # mesh export + watertight/topology report
./build/printsdf_cli save scene.json       # write the editable scene
./build/printsdf_cli load scene.json       # read it back
./build/printsdf_cli selftest              # save -> load -> render -> export round trip
```

## Export and how to prove the files are usable

Export is a conversion, not a guarantee, so every export is checked twice:

```powershell
.\build\printsdf_cli.exe export out.obj 128       # dual-grid surface nets -> OBJ
.\build\printsdf_cli.exe export out.stl 128       # ... and binary STL
.\build\printsdf_cli.exe validate out.obj         # re-read the file from disk and check it
python scripts\validate-with-trimesh.py out.obj out.stl   # independent third-party check
```

`validate` re-parses the written file (welding the unindexed STL vertices), then reports boundary
edges, non-manifold edges, degenerate triangles, Euler characteristic, winding and volume, plus a
print-scale hint (1 model unit = 1 mm in slicers). It passes only for a single watertight, manifold,
outward-oriented, genus-0 solid - and it fails truncated files and meshes with a missing face, which
keeps it honest. The full evidence package (Blender / 3D Builder / slicer steps) is in
`docs/export-validation.zh.md`.

## End-to-end demo

`docs/demo/story.mp4` is a 24 s captioned walkthrough of one session: sculpt -> save (`scene.json`)
-> export (`out.obj` + `out.stl`, watertight report) -> reload. The twelve frames are rendered by
the same engine, and the numbers in the captions come from the run itself.

```powershell
.\build\printsdf_cli.exe story story_out 128 720 540   # regenerate frames + files
python scripts/make-story-video.py                      # rebuild docs/demo/story.mp4
```

See `docs/demo/README.md` for the step list; `docs/demo/storyboard.png` is the contact sheet.

## Part 2 - neural implicit SDF with manufacturability attributes

`neural/` learns the part-1 recordings (distance, wall thickness, overhang, material/source) as a
DeepSDF-style latent field, and exports the runtimes the later parts need: TorchScript / ONNX
models, baked 64^3 attribute volumes for the real-time heatmap, and a marching-cubes export of
the learned zero level set.

```powershell
python -m neural.run_all            # record -> train -> evaluate -> export (~5 min, ROCm torch)
```

Design, results and the acceptance numbers are in `neural/README.md` and
`docs/p2-neural-sdf.zh.md`; the recording entry point is `printsdf_cli dataset`.

## Verify the build

```bash
./build/printsdf_tests          # 232 checks, "ALL TESTS PASSED"
./build/printsdf_cli selftest   # six-model gallery + strokes + brush shapes + clay -> "PASS (0 failures)"
./build/printsdf_cli stroke-sim out.obj 96      # one drag -> one stroke, watertight
./build/printsdf_cli brush-shapes brush_ 96     # five cross-sections, all watertight
./build/printsdf_cli clay-demo clay.obj 96      # boolean vs clay volume
./build/printsdf_cli validate out.obj               # independent re-read + printable checks
./build/printsdf_cli shape-plaque p.ppm p.obj 128   # five cross-sections on one plaque
./build/printsdf_cli feel-plaque  p.ppm p.obj 128   # boolean vs clay on one plaque
```

Expected highlights: `232 checks, 0 failures`; `selftest: PASS (0 failures)`; every exported preset
and stroke `boundary 0, non-manifold 0, closed yes`; brush-shape volumes
ball 0.9536 / box 0.9687 / plate 0.9107 / rod 0.9060 / cone 0.9260; clay 1.0075 vs boolean 0.9536.

Figures: `docs/presets-grid.png` (six models), `docs/sculpt-tutorial.png` (four sculpting steps),
`docs/brush-shapes.png` (five brush cross-sections and the two feels), `docs/painter-tools.png`
(view-space brush, clay profiles, X symmetry).

Acceptance checklist for the painter tools (commands, expected numbers, GUI steps):
`docs/verify-painter-tools.zh.md`.

## Layout

```
include/printsdf/   public SDF interface, primitives, CSG operators
src/core/           primitives, operators, JSON writer
src/render/         CPU reference renderer (sphere tracing)
src/cli/            command-line front end
tests/              unit tests (no external framework)
presets/            scene descriptions (JSON)
shaders/            GLSL backend (W1)
docs/               interface contract, module list, workflow, team notes
exp/                experiment harness (W1: E1–E4)
```

## Contracts (do not break)

1. `eval(p)` returns a **signed distance**: negative inside, positive outside, zero on the
   surface, and never over-estimates the true distance (conservative).
2. `grad(p)` is the outward normal direction; for exact fields `|grad| == 1`.
3. `lipschitz()` returns a bound `K >= 1` with `|f(p) - f(q)| <= K * |p - q|`. The safe
   marching step is `eval(p) / lipschitz()` — see `SdfNode::eval_scaled`.
4. `aabb()` must contain every surface point. Renderers and exporters rely on it.
5. `write_json()` follows the schema in `docs/interface.md`.

## Team

Five people, roles P1–P5 — see `docs/team-notes.zh.md`. Workflow rules and branch naming are
in `CONTRIBUTING.md`. Proposal and module list: `docs/proposal.pdf`, `docs/modules.md`.

## License

Course project. Third-party components are acknowledged in the final report; see
`docs/credits.md` (added when the first dependency lands).
