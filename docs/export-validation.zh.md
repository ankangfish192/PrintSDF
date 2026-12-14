# 如何证明导出的文件"能用"

> 一句话：**能用 = 它被独立地重新读回来后，仍然是一个封闭、流形、朝向一致、单一实体的体积**，
> 并且第三方软件能打开、切片器愿意切片。下面给出三层证据和逐条命令。

---

## 1. 我们的导出管线（先讲清楚导出是怎么发生的）

```
SDF 场景（场景树 eval/grad/lipschitz）
   └─ surface_nets(node, bounds, resolution)     对偶网格：每个"符号变化的体素"放一个顶点
        └─ Mesh { positions, triangles }
             ├─ write_obj()  → ASCII OBJ：v 顶点行 + f 1-based 索引
             └─ write_stl()  → 二进制 STL：80 字节头 + uint32 三角形数 + 每个三角形 50 字节
```

- **为什么水密**：对偶网格对每个跨越表面的体素生成顶点，并按符号方向连接相邻顶点，表面天然闭合；
  所以它不像 Marching Cubes 那样需要查表消歧（代价是形状略"圆润"）。
- **触发方式**：GUI 里按 **`E`**（导出 `out.obj` + `out.stl`，HUD 打印三角形数/`closed`/体积）；
  命令行 `printsdf_cli export out.obj 128`；全链路演示 `printsdf_cli story`。
- **实测开销**（球 + 9 条笔画，本机）：128³ → 135,372 三角形，OBJ 4.8 MB / STL 6.8 MB，导出约 1–2 s；
  96³ → 约 88,628 三角形。

> ⚠️ 文件写在**进程的当前目录**。双击 exe 启动时目录可能是桌面；从命令行启动则在你 cd 的目录。
> 用 `E` 后看 HUD 提示或从启动目录找 `out.obj` / `out.stl`。

## 2. "能用"的判定标准（6 条硬指标）

| 指标 | 含义 | 不满足会怎样 |
|---|---|---|
| 边界边 = 0 | 每条纹边都被 2 个三角形共享 | 有洞，切片器无法判断内外 |
| 非流形边 = 0 | 没有一条边被 3 个以上三角形共享 | 切片器报错/修复不确定 |
| 退化三角形 = 0 | 没有零面积三角形 | 法线无法定义，切片出现碎线 |
| 朝向一致且体积 > 0 | 所有三角形绕向统一、法线朝外 | 内外翻转，切片成空壳 |
| 单一连通体 | 只有一个 shell（不是多个分离块） | 打印时零件散开 |
| 欧拉示性数 V−E+F = 2 | 亏格 0 的封闭曲面（没有把手/隧道） | 有隧道时仍可打印，但要说明 |

> 注：亏格 0 是"最保守"的标准；如果模型本来就有孔（比如杯子把手的通道），欧拉数会是 0 或负，
> 这时"可打印"仍然成立，只是校验器会提示不是 genus 0。

## 3. 三层证明（从弱到强）

### 第 1 层：导出时自带报告（最弱，但最方便）

```powershell
.\build\printsdf_cli.exe export out.obj 128 1        # 1 = 球
```

```
  resolution   : 128^3
  vertices     : 67688
  triangles    : 135372
  edges        : boundary 0, non-manifold 0
  components   : 1
  volume       : 0.904491
  closed       : yes
```

### 第 2 层：独立复读校验（推荐作为主要证据）

`validate` 命令**不信任内存里的网格**：它重新打开文件、按格式解析（STL 还会先把重复顶点焊起来，
因为 STL 是无索引格式），再重新算一遍拓扑。

```powershell
.\build\printsdf_cli.exe validate out.obj
.\build\printsdf_cli.exe validate out.stl
```

实测输出（两个格式完全一致）：

```
validate: out.obj (OBJ, 4766664 bytes)
  vertices 67688   triangles 135372   min edge 0.0000048   max edge 0.0171556
  bbox  1.200 x 1.200 x 1.200   (diagonal 2.078, model units)
  boundary edges 0   non-manifold edges 0   degenerate triangles 0
  components 1   euler V-E+F 2   signed volume 0.904491
  watertight YES   outward winding YES
  scale hint: at 1 unit = 1 mm this is 2.1 mm across; scale x19.25 for 40 mm
  checks: watertight, manifold, consistent winding, genus 0, single body
  verdict: PASS - the file re-imports as one printable solid
```

**它还真的会报错**（负样本，证明不是"只会 PASS"）：

| 我故意做的坏文件 | 校验器输出 |
|---|---|
| STL 截掉最后一个三角形 | `PARSE FAILED - the file is truncated` → `verdict: FAIL` |
| OBJ 删掉一个面 | `boundary edges 3`、`watertight NO` → `verdict: FAIL` |

### 第 3 层：第三方软件导入（最有说服力）

**a) trimesh（Python，脚本已放在仓库里，最容易复现）**

```powershell
python -m pip install trimesh
python scripts\validate-with-trimesh.py out.obj out.stl
```

本机实测：

```
== out.obj
   vertices 67688  faces 135372
   watertight True  winding consistent True
   volume 0.904491  area 4.5231
   euler number 2  bodies 1  degenerate faces 0
   verdict PASS (watertight, manifold, genus 0, single body)
== out.stl
   ... 与 OBJ 完全一致 ...
2/2 files pass independent validation
```

**b) Blender（免费，老师最认）**

1. `File → Import → Wavefront (.obj)` 或 `STL (.stl)`；
2. 切到 `Layout` 视图，`N` 面板 → `Item` 看三角面数；
3. `Edit → Preferences → Add-ons` 启用 **Mesh: 3D-Print Toolbox**；
4. 侧栏 `3D-Print` 标签 → `Check All`，期望：
   - **Non-Manifold Edges: 0**
   - **Zero Faces / Zero Edges: 0**
   - **Volume > 0**（且与 `validate` 的体积一致，单位是立方模型单位）

**c) Windows 自带 3D Builder / 3D 查看器**

直接双击打开 `.stl`；3D Builder 若检测到问题会弹"修复"提示——**不弹**就说明是有效实体。

**d) 切片器（最贴近"能不能打印"）**

PrusaSlicer / Cura / Orca / Bambu Studio：拖入 `out.stl` → 看是否报警 → `Slice`。
切片成功且预览里有正常的壳层/填充，就证明模型是封闭实体。
**注意单位**：切片器把 1 个模型单位当 1 mm，我们的球是 1.2 单位 ≈ 1.2 mm，需要放大（见下一节）。

## 4. 单位与比例（最容易踩的坑）

我们的 SDF 用**无量纲模型单位**（球半径 0.6）。导出文件里没有单位信息：

- STL 规范本身不存单位；OBJ 也不存。
- 切片器/打印机默认 **1 单位 = 1 mm**。

所以打印前要缩放。`validate` 会直接给出建议：

```
scale hint: at 1 unit = 1 mm this is 2.1 mm across; scale x19.25 for 40 mm
```

- 切片器里：选中模型 → `Scale` → 输入 `1925%`（或先统一放大）；
- 或者在 Blender 里 `S` 输入 `19.25` 再导出；
- 想让工具直接导出目标尺寸：调大 `resolution` 不影响尺寸，尺寸由场景参数字典决定（后续可加 `--scale` 参数）。

## 5. 报告/答辩放什么（最小证据包）

| # | 内容 | 从哪来 |
|---|---|---|
| 1 | `validate` 的 PASS 输出（OBJ 一张、STL 一张） | `printsdf_cli validate out.obj` / `out.stl` |
| 2 | trimesh 的 PASS 输出 | `python scripts\validate-with-trimesh.py out.obj out.stl` |
| 3 | Blender 3D-Print Toolbox 的 `Non-Manifold Edges: 0` 截图 | 上面的 b) 步骤 |
| 4 | 切片器的切片预览截图（有壳层/填充） | 上面的 d) 步骤 |
| 5 | 一个负样本（故意删一个面 → FAIL） | 上面的负样本表，证明校验器不是摆设 |

## 6. 常见问题

| 现象 | 原因 | 处理 |
|---|---|---|
| 校验器说 `PARSE FAILED` | 文件被截断 / 不是二进制 STL | 重新导出；OBJ/STL 都用本工具写的 |
| `watertight NO`、`boundary edges > 0` | 网格有洞（通常是场景边界裁剪） | 用 `validate` 看边界数量；确认导出分辨率与场景包围盒；必要时提高分辨率 |
| `euler V−E+F ≠ 2` | 模型有隧道/把手（亏格 ≠ 0） | 正常可打印；在报告里说明亏格 |
| 切片器里模型很小/很大 | 单位问题 | 按 `scale hint` 缩放 |
| Blender 导入后是"散的" | 用了非本工具导出的 STL，或顶点未焊 | 本工具导出的 STL 已焊好；导入时勾选 `Merge Vertices` |
| 体积符号为负 | 法线朝内 | 我们导出保证朝外；若第三方工具显示负数，用 `Recalculate Normals` |

## 7. 一键复现（写进报告附录）

```powershell
cd PrintSDF
.\build\printsdf_cli.exe export out.obj 128 1
.\build\printsdf_cli.exe export out.stl 128 1
.\build\printsdf_cli.exe validate out.obj
.\build\printsdf_cli.exe validate out.stl
python -m pip install trimesh
python scripts\validate-with-trimesh.py out.obj out.stl
```
