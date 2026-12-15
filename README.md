# PrintSDF

[![build-and-test](https://github.com/cici-lab/PrintSDF/actions/workflows/ci.yml/badge.svg)](https://github.com/cici-lab/PrintSDF/actions/workflows/ci.yml)

**A manufacturability-aware SDF modeling tool with in-domain defect detection and repair.**

CS440/SE440 Computer Graphics — Final Project (Option 2, difficulty ★★½).

PrintSDF turns a signed-distance-field (SDF) modeling session into something that can be
manufactured: it reports directional wall thickness, overhang candidates and feature-scale
loss *while the model is edited*, repairs thin walls and sharp tips **without leaving the
implicit representation**, and exports a triangle mesh whose closure and sliceability are
checked instead of assumed.

> **中文使用说明（当前整合版 · 含实时查看器、CLI、神经网络）**：[docs/USAGE.zh.md](docs/USAGE.zh.md)

> **第四项验收**　[57 秒切片演示](docs/qa/2026-12-13/demo.mp4) · [场景存读、网格与壁厚复测](docs/qa/2026-12-15/) · [切片数据与交互报告](docs/qa/2026-12-13/)

---

## 实时壁厚与悬垂热力图 · SDL3 Viewer

`printsdf_viewer_sdl` 在原生 SDF 模型表面显示壁厚、悬垂角和风险。转动或雕刻时更新预览，停止交互后自动生成 1280×720 精化帧。不用先导出网格，不依赖 CUDA；热力图由 CPU 多线程计算。原来的 `printsdf_viewer.exe` 是 Win32 雕刻工具，不含新热图，也不用 SDL3。

### 演示视频（30 秒，真实操作回放）

![实时壁厚与悬垂热力图演示](docs/demo/heatmap-demo.mp4)

依次演示：模型旋转 → 壁厚热图（蓝=厚、红=薄，`-`/`=` 调阈值）→ 杯壁实时雕刻（热图随笔画刷新，松手精化）→ 撤销/重做 → 桥底悬垂检查。视频为实际操作回放，不能当作帧率基准；分镜与校验说明见 [docs/demo](docs/demo/README.md)。

### 功能一览

- **实时热力图**：`T` 循环 普通着色 → 壁厚 → 悬垂；`-`/`=` 调阈值；Oklab 感知均匀色带 + 安全区临近阈值拉伸 + 阈值柔化过渡（二值 `risky()` 判定不变）；悬停任意表面直接读数值（壁厚单位 `u`，悬垂为相对 `+Y` 的角度）
- **雕刻**：连续笔画即一次撤销单位；加/挖、5 种手感、6 种笔刷形状、`X=0` 镜像、`Ctrl` 起笔反向
- **按钮工具栏**：预设 1–6、热图、阈值、雕刻、镜像、撤销/重做、保存/打开/导出/导入、帮助 —— 全部等价按键，验收回放会真实点击回归
- **导入模型**：三角面 OBJ / 二进制 STL → 多线程体素化为距离场；热图、探针、雕刻、导出照常工作，`Z` 可撤销导入
- **两级渲染**：交互中 320×180 预览（实测锁 60 FPS、0 丢帧）→ 松手约 150 ms 后 1280×720 精化
- **导出与存读**：`E` 导出 `out.obj` + `out.stl`（自动校验封闭性/体积），`S`/`O` 场景 `scene.json` 往返逐位一致
- **跨平台 SDL3**：macOS（Cocoa/Metal）、Windows（MSVC/direct3d11）与 Linux（Ubuntu 24.04，GCC 13，`dummy/software` + `Xvfb` 离屏回放）均已跑通同一 CMake 入口

### 代码入口与 API

| 接入点 | 用途 |
|---|---|
| [`probe`, `HeatOptions`, `Sample`](src/render/surface_probe.h) | 从表面点和法线测量法向壁厚或相对世界 `+Y` 的悬垂角；先检查 `known()`，再读取 `value` 或用 `risky()` 判定。 |
| [`RenderSettings`, `render_cpu_threaded`](src/render/cpu_renderer.h) | 写入调用方提供的行优先 RGB 缓冲区；可选逐像素 `Sample` 输出和风险/未知统计。 |
| [`Snapshot`, `Frame::at`](src/viewer/frame.h) / [`Scheduler`](src/viewer/frame_scheduler.h) | 界面提交带版本的快照；后台渲染；悬停从当前呈现帧读取，与画面保持一致。 |
| [`build_mesh_field`](include/printsdf/mesh_field.h) | 把三角面网格转成可参与 CSG 的距离场节点；注册表模式也可复用为"外部场加载器"（深度学习预测场接入点）。 |

以上是项目内 C++ 接口，不是 HTTP API 或稳定的外部 ABI。冻结的 [SDF 接口](docs/interface.md) 和现有 `scene.json` 格式不变；接口约定、测试位置与性能指标见 [维护者交接](docs/realtime-viewer.zh.md#维护者交接)。

### 交接与验证

上手三步：`5` → `T` 看薄壳壁厚（外壁读约 `0.05 u`，按两次 `-` 降阈值、同点读数不变）；`4` → `Tab` → `2` 杯壁切削看实时热图（`Z` 撤销、`Ctrl+Y` 重做）；`Tab` → `6` → `T` 转到桥底看悬垂（桥底 ≈ `180°`，灰色是未知不是安全）。

接手时先跑 `--smoke` 与 `--replay acceptance --output <空目录>`，再用 `exp/bench_viewer.py` 单独测性能；报告注明驱动、分辨率与有效帧率，离屏测试不作桌面验收。当前验证状态：

- **macOS arm64（Cocoa/Metal）**：功能全通过；原生 720p 杯·壁厚 26.0–26.2 FPS，低于 30 FPS 团队目标。
- **Windows 10（MSVC/Ninja/direct3d11，`verify-win.py` 全自动流水线）**：指纹比对、8 项 CTest、桌面冒烟、回放 `ACCEPTANCE PASS`、帧证据全部通过；预览 320×180 全场景锁 60 FPS、0 丢帧。原生 720p 杯·壁厚 **15.3–15.8 FPS**，同样未达 30 FPS 目标。已启用 `/arch:AVX2`，瓶颈为 CPU 采样延迟而非指令集 —— **GPU 计算迁移列入 V2 路线**。
- **Linux（Ubuntu 24.04.4 LTS，GCC 13.3 / CMake 3.28.3）**：离线默认构建 7/7 CTest、同一 CMake 入口 SDL3 构建 8/8 CTest，以及 `dummy/software` 与 `Xvfb`（`x11/opengl`）两组离屏 `--smoke`、`--replay acceptance` 与 15 帧图像校验全部通过（按规范记为离屏功能验证，不等同物理桌面人工验收）。

### 构建与运行（Windows PowerShell）

需要 CMake 3.20+、支持 C++17 的 MSVC 工具链，以及 SDL3 3.4.22（下例允许 CMake 下载固定版本并校验哈希）。

```powershell
cmake -S . -B build-portable -DPRINTSDF_BUILD_SDL_VIEWER=ON -DPRINTSDF_FETCH_SDL3=ON
cmake --build build-portable --config Release --parallel 4
ctest --test-dir build-portable -C Release --output-on-failure --no-tests=error
.\build-portable\Release\printsdf_viewer_sdl.exe
```

最后一行为 Visual Studio 多配置生成器的路径。用 Ninja 等单配置生成器时，配置加 `-DCMAKE_BUILD_TYPE=Release`，可执行文件在 `build-portable` 根目录。macOS/Linux 构建、离线依赖与完整键位见 [Viewer 使用与验证说明](docs/realtime-viewer.zh.md)。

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
| `I` | import a model (triangular OBJ / binary STL); strokes keep working on top |
| `H` / `Esc` | help overlay / quit |

The SDL viewer window also has a clickable **toolbar** (bottom strip) mirroring the main
actions: presets `1`..`6`, map `T`, threshold `-`/`+`, SCULPT `Tab`, mirror `M`,
undo/redo `Z`/`Ctrl+Y`, save/load/export/import `S`/`O`/`E`/`I`, help `H`. Clicking a preset
button leaves sculpt mode first, then switches the scene. The acceptance replay clicks these
buttons through the real SDL queue, so they stay regression-tested.

**Import** turns the mesh into a signed distance field (BVH closest-point + ray-parity
signs, multi-threaded voxelization). The model is normalized into the preset working
volume (centered, longest side 1.15), so it orbits like the built-ins; heat maps, probes,
sculpting and STL/OBJ export all work on it. `Z` undoes an import; presets `1`..`6` drop it.
Scenes saved with `S` store the mesh path and re-convert on load.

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
./build/printsdf_tests          # 265 checks, "ALL TESTS PASSED"
./build/printsdf_cli selftest   # six-model gallery + strokes + brush shapes + clay -> "PASS (0 failures)"
./build/printsdf_cli stroke-sim out.obj 96      # one drag -> one stroke, watertight
./build/printsdf_cli brush-shapes brush_ 96     # five cross-sections, all watertight
./build/printsdf_cli clay-demo clay.obj 96      # boolean vs clay volume
./build/printsdf_cli validate out.obj               # independent re-read + printable checks
./build/printsdf_cli shape-plaque p.ppm p.obj 128   # five cross-sections on one plaque
./build/printsdf_cli feel-plaque  p.ppm p.obj 128   # boolean vs clay on one plaque
```

Expected highlights: `265 checks, 0 failures`; `selftest: PASS (0 failures)`; every exported preset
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
