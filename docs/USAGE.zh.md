# PrintSDF 使用说明（当前 `main` 整合版）

> 适用提交：`c06d6e8` 之后的 `main`。这一版把三条工作线合在同一个仓库里：
> **① 雕刻 / 存读 / 导出**（Part 1） + **② 实时壁厚与悬垂热力图**（SDL3 查看器） +
> **③ material/source 属性记录与离线分析** + **④ 神经网络隐式 SDF**（`neural/`）。

---

## 1. 这个工具能做什么

| 能力 | 入口 | 一句话 |
|---|---|---|
| 捏（雕刻） | `printsdf_viewer_sdl.exe` | 按住左键拖 = 一条连续笔画；6 种截面、5 档手感、X 对称、撤销/重做 |
| 实时热力图 | 同上，按 `T` | 边捏边看壁厚 / 悬垂角，悬停读数值，红=风险 |
| 存 / 读 | `S` / `O` → `scene.json` | 笔画位置、法线、笔刷语义完整往返（几何零误差） |
| 导出 + 校验 | `E` → `out.obj` / `out.stl`，`validate` | 对偶网格（surface nets）→ 水密流形；独立复读校验 |
| 属性分析 | `printsdf_cli attrs/probe/heatmap/report/...` | 记录 distance + material + source，出 CSV/PLY/BMP/HTML 报告 |
| 神经网络 | `python -m neural.run_all` | DeepSDF 式 auto-decoder 学 SDF + 厚度/悬垂/材质，导出 TorchScript/ONNX/64³ bake |

这个工具的两个核心约定：

- **1 模型单位 = 1 mm**（切片器视角）。导出前看 `validate` 给出的 scale hint，例：宽 1.8 u → ×22.48 得 40 mm。
- **未知值不等于 0**：探针解不出来就是 `Unknown`（灰），`material = -1` 也是"不知道"，不参与平均、不当作安全。

---

## 2. 构建（Windows 已验证）

需要 CMake ≥ 3.20、C++17 编译器。实时查看器需要 SDL3 3.4.22（首次构建联网下载，约 20 分钟）。

### MinGW + Ninja（本机实测通过）

```powershell
cd C:\Users\33852\Desktop\图形学\PrintSDF
cmake -S . -B build-rt -G Ninja -DCMAKE_CXX_COMPILER=g++ -DCMAKE_BUILD_TYPE=Release `
      -DPRINTSDF_BUILD_SDL_VIEWER=ON -DPRINTSDF_FETCH_SDL3=ON -DPRINTSDF_BUILD_VIEWER=ON
cmake --build build-rt
```

已下载过 SDL3 想复用（不联网）：

```powershell
cmake -S . -B build-rt -G Ninja -DCMAKE_CXX_COMPILER=g++ -DCMAKE_BUILD_TYPE=Release `
      -DPRINTSDF_BUILD_SDL_VIEWER=ON -DPRINTSDF_BUILD_VIEWER=ON `
      -DFETCHCONTENT_SOURCE_DIR_SDL3="C:/Users/33852/Desktop/图形学/PrintSDF/.workbuddy/tmp/zrz-rt-build/_deps/sdl3-src"
```

> MSVC 同样可编：`cmake -S . -B build-portable -DPRINTSDF_BUILD_SDL_VIEWER=ON -DPRINTSDF_FETCH_SDL3=ON`，
> 查询器产物在 `build-portable\Release\printsdf_viewer_sdl.exe`（见根 README）。
> 构建偶发链接器 `g++.exe` 挂死（CPU 时间 0）是环境问题，kill 后重跑 `cmake --build build-rt` 即可。

### 产物（`build-rt\`）

| 文件 | 用途 |
|---|---|
| `printsdf_viewer_sdl.exe` | **推荐**：SDL3 查看器 + 实时热力图 |
| `printsdf_viewer.exe` | 旧 Win32 雕刻查看器，**没有**热力图 |
| `printsdf_cli.exe` | 命令行：分析、导出、校验、存读、神经数据 |
| `printsdf_tests.exe`、`test_*.exe` | 单元测试（ctest 注册的 8 项） |

---

## 3. 实时查看器操作（`printsdf_viewer_sdl.exe`）

```powershell
cd C:\Users\33852\Desktop\图形学\PrintSDF
.\build-rt\printsdf_viewer_sdl.exe
```

### 3.1 三分钟上手路径

1. 启动是球 → 按 **`5`**（薄壳模型）→ 按 **`T`** 进厚度模式
2. 鼠标移到外壁，右上角读 `0.0xxx u`，颜色变红 → 按两次 **`-`** 把阈值从 0.06 降到 0.04：
   **同一点读数不变，颜色变安全**（只改判定不改数值）
3. 按 **`4`**（杯子）→ **`Tab`** 进雕刻 → **`2`** 挖料 → 按住左键在杯壁慢拖：
   热图随笔画实时刷新，松手约 150 ms 后精化
4. **`Z`** 撤销 → **`S`** 存 → **`E`** 导出 → 终端里跑 `validate`

### 3.2 键位表

| 输入 | 作用 |
|---|---|
| `1`–`6` | 预设：球 / 方盒 / 哑铃 / 杯 / 薄壳 / 桥（在雕刻模式下 `1`/`2` 是加料/挖料） |
| `0` | 自定义底座（`B` 切换 CSG 模式） |
| **`T`** | 热图模式：Normal → Thickness → Overhang |
| **`-` / `=`** | 阈值 −/+（厚度 ±0.01 u，悬垂 ±5°；只改判定） |
| `Tab` / 按住 `Space` | 进入 / 临时进入雕刻 |
| 左键拖动 | 雕刻：画一条连续笔画（ORBIT 模式下是旋转） |
| 右键 / 中键拖动 | 旋转视角（雕刻模式也能转） |
| 滚轮 / 方向键 / PgUp PgDn | 缩放 / 旋转 |
| `3` | 切换笔刷截面：ball → box → plate → rod → cone → pill |
| `4` | 切换手感：boolean → clay → clay-dome → clay-plateau → clay-spike |
| `V` | 笔刷空间：surface（随法向）/ view（屏幕空间贴片） |
| `M` | X 对称：每笔提交时镜像出 `x → -x` 的副本 |
| `Ctrl`（按住） | 反向笔刷 |
| `[` / `]` | 笔刷半径 −/+ |
| `,` / `.` | 融合强度（blend）−/+ |
| `Z` / `Ctrl+Y` | 撤销 / 重做（一次拖动 = 一步） |
| `X` | 清空所有笔画 |
| `S` / `O` / `E` / `I` | 存 `scene.json` / 读 / 导出 `out.obj` + `out.stl` / 导入外部 OBJ 或 STL |
| `D` | 调试用合成笔画（9 点） |
| `H` / `Esc` | 帮助浮层 / 退出 |

鼠标悬停表面即读当前显示帧的采样值（灰色 = Unknown）。底部工具栏有等价按钮（验收回放会真实点击）。

### 3.3 保存 / 导出的文件落在哪

- 路径 = **进程当前目录**（`App::folder = "."`）。从项目根启动 → 就在项目根；双击 exe → 在 `build-rt\`。
- 文件名固定：`scene.json`、`out.obj`、`out.stl`。**同名已存在时要连按两次**（第一次只提示 "Press S/E again to replace…"）。
- `S`/`O`/`E` 的 HUD 提示现在会显示**真实路径**（中文在点阵字体里显示为 `?`），同时 `printf` 到终端。
- `out.obj` 拖进任意网格查看器/Blender；`out.stl` 拖进切片器；导入 `I` 支持三角 OBJ / 二进制 STL（体素化成 SDF，归一化最长边 1.15）。

### 3.4 命令行参数（自动化回归）

```powershell
.\build-rt\printsdf_viewer_sdl.exe --smoke
.\build-rt\printsdf_viewer_sdl.exe --replay acceptance --output <空目录>
.\build-rt\printsdf_viewer_sdl.exe --benchmark --output <目录>
```

`--replay acceptance` 用真实 SDL 事件队列跑完整操作序列并读回帧（本机 `video=windows renderer=direct3d11` → `ACCEPTANCE PASS`，33 帧）。

### 3.5 热力图的默认阈值与渲染策略

- 厚度：`value < thin`（默认 **0.06**）；悬垂：`angle > 90 + 45 = 135°`（默认 `angle = 45`）。
- 厚度定义：沿内法线首次穿出距离（`normal_exit`）；悬垂：`acos(n·+Y)`。
- **两级负荷**：交互中 320×180 预览（快速探针 ≤64 步）；松手静止约 150 ms 后升到 1280×720 全量（128 步）。
- **读数与颜色同源**：悬停读当前显示帧的采样数组，数字和颜色永远一致。
- 色带：Oklab 6 停靠点插值 + 安全区向阈值非线性拉伸；二值 `risky()` 和风险像素计数不受色带影响。

---

## 4. 命令行 `printsdf_cli.exe`

所有分析/导出命令的 `[scene]` 参数都可以是：
**预设编号（1–6）** 或 **`scene.json` 的路径**（自己捏的模型也能直接分析/导出）。

> ⚠️ **参数顺序不一致**：
> - 分析类：`<cmd> <prefix> [scene] [res] …`（**先 scene 后 res**）
> - `export`：`export <file> [res] [scene]`（**先 res 后 scene**）
> - `dataset`：`dataset <prefix> <scene> [res] [uniform] [near] [seed]`

### 4.1 常用命令速查

```powershell
$EXE = ".\build-rt\printsdf_cli.exe"

# 选模型
& $EXE presets                                # 列出 6 个预设
& $EXE save my.json 4                         # 存 preset 4（杯）为场景文件

# 分析（吃 preset 或 scene.json）
& $EXE attrs  0.5 0 0 my.json                 # 点采样：f, material, source, grad
& $EXE probe  0.45 0.1 0.05 my.json           # 最近表面点的法线、厚度、悬垂、coverage
& $EXE report rpt my.json 64                  # 水密/流形/边界环/export-ready 报告（txt+json）
& $EXE heatmap hm my.json 64 material         # 按 material / normal / medial / exit / overhang 着色
& $EXE heatmap hm my.json 64 normal 0.06      # 厚度热图 + 阈值
& $EXE histogram hi my.json 64                # 体内 2|f| 分布
& $EXE opening op my.json 64 0.05 0.15 0.40   # 开运算扫描 → 最大安全修复半径
& $EXE bundle bnd my.json 64                  # report + histogram + opening + heatmap 一次出全
& $EXE export out.obj 64 my.json              # 导出 own scene（先 res 后 scene！）
& $EXE export out.stl 64 my.json
& $EXE validate out.obj                       # 独立复读校验（PASS/FAIL）
& $EXE dataset dset my.json 48 2000 1000 7    # 导出神经训练数据（表面属性 + 体采样）
& $EXE selftest                               # 存→读→渲染→导出往返自检
```

### 4.2 分析产物（`heatmap` / `report` / `bundle`）

以 `<prefix>` 为前缀写在当前目录：
`*_heatmap.ply`（顶点色）、`*_heatmap.obj` + `.mtl`、`*_heatmap.bmp`、`*_heatmap.csv`、`*_heatmap.html`。
CSV 每顶点 22 列：`vertex,x,y,z,distance,material,source,nx,ny,nz,normal_exit,normal_resolved,min_exit,medial_2f,tested,resolved,coverage,status,overhang_deg,overhang_candidate,feature_radius,value,value_mm,known`。
字段字典见 `docs/analysis_fields.md`，接口契约见 `docs/interface.md`。

`report` 输出 `<prefix>_report.txt` 与 `<prefix>_report.json`；空网格会诚实报 `closed: NO` / `export-ready: NO`（退出码 1）。

### 4.3 导出与校验（答辩可现场跑）

```powershell
& $EXE export out.obj 128 my.json
& $EXE export out.stl 128 my.json
& $EXE validate out.obj
& $EXE validate out.stl
python scripts\validate-with-trimesh.py out.obj out.stl   # 第三方独立校验
```

`validate` 会从磁盘重新解析文件，报告 boundary edges / non-manifold / 退化三角形 / 欧拉数 / 绕向 / 体积 + 打印缩放提示（scale hint）。只有"单实体、水密、流形、朝外、genus 0"才 PASS；它也会对截断文件/缺面网格报 FAIL。

### 4.4 用自己捏的模型跑完整链

```powershell
# 在查看器里捏 -> S 存 scene.json -> 然后：
& $EXE report  rpt .\scene.json 64
& $EXE heatmap hm  .\scene.json 64 material
& $EXE bundle  bnd .\scene.json 64
& $EXE export  out.obj 64 .\scene.json
& $EXE validate out.obj
```

---

## 5. 神经网络部分（`neural/`）

`neural/` 用 **DeepSDF 式 auto-decoder**（每场景 32 维隐码 + 共享 6×256 SiLU MLP，4 阶 sin/cos 编码）
把 Part 1 记录的数据学成隐式场，一次前向输出 5 个头：
`sdf`、`thickness`、`medial`、`overhang_cos`、`material_logits`。

### 5.1 运行

依赖：`torch`、`numpy`、`pandas`、`scipy`、`scikit-image`、`scikit-learn`、`matplotlib`、`trimesh`、`onnxruntime`。

```powershell
# 本机 Python 3.11 已有 torch 2.6.0+cu124（CUDA 可用），只缺 scikit-image：
"C:\Users\33852\AppData\Local\Programs\Python\Python311\python.exe" -m pip install scikit-image -i https://pypi.tuna.tsinghua.edu.cn/simple

cd C:\Users\33852\Desktop\图形学\PrintSDF
# 冒烟（约几分钟）
python -m neural.run_all --steps 600 --recon-res 48
# 完整（文档记录约 4–6 分钟，取决于 GPU）
python -m neural.run_all
```

参数：`--steps 8000 --hidden 256 --layers 6 --latent 32 --resolution 96 --uniform 60000 --near 40000 --device cuda --data-dir <dir>`；
`--skip-data` 复用已有数据，`--resume` 复用已有 `model.pt`。

### 5.2 产物（`exp/data/neural/`，已 git-ignore）

| 文件 | 内容 |
|---|---|
| `scenes/*.json` | 28 个场景目录（6 预设 + 18 参数化 + 4 带笔刷） |
| `<stem>_surface.csv` / `<stem>_volume.csv` | 表面属性 / 体积距离采样（来自 `printsdf_cli dataset`） |
| `model.pt` | 权重 + 隐码 + 场景表 + 训练历史 |
| `neural_sdf.ts` / `.onnx` | TorchScript / ONNX 推理运行时 |
| `bake/<stem>.npz` | 64³ 属性体，供实时查看器采样 |
| `predicted/<stem>_thickness.*` | 逐顶点预测厚度（PLY + CSV + 摘要） |
| `eval/metrics.{json,csv}`、`figures/*.png`、`p2_summary.json` | 指标与图 |

### 5.3 文档中的参考指标

带内 SDF MAE 0.00204、厚度相对误差 1.48%、悬垂角 1.15°、材质分类 99.97%、Chamfer 0.0056、28/28 导出 watertight、推理 5.06 M 点/秒（RX 7900 XTX）。
设计局限见 `docs/p2-neural-sdf.zh.md`：每场景一个隐码（不是通用生成器）、远场只有符号没有距离语义、薄于约 2 格的壁在 96³ 重建会丢。

---

## 6. 验证状态（本机，2026-12-15）

| 项 | 结果 |
|---|---|
| `printsdf_tests.exe` | **265 checks, 0 failures** |
| `ctest`（`build-rt`） | **8 / 8 passed** |
| `--replay acceptance` | **ACCEPTANCE PASS**（direct3d11，33 帧） |
| `report` 对 `scene.json`（杯 + 4 笔画，64³） | 16,416 顶点 / 32,828 三角 / boundary 0 / export-ready yes |
| `heatmap … material` 同场景 | material 顶点数 {0: 15272, 1: 71, 3: 858, 4: 215} |
| `report` 空网格负例（res=1） | closed NO / export-ready NO，退出码 1 |
| `validate out.obj/stl`（根目录已有导出） | **PASS** |
| `neural/` C++ 侧单测 | 263 checks 0 failures（分支自带）；Python 完整训练未在本机跑完（缺 scikit-image） |

---

## 7. 已知限制 / FAQ

| 现象 | 原因与处理 |
|---|---|
| `S`/`E` 后找不到文件 | 文件落在**进程当前目录**；从项目根启动，或看终端打印的路径 |
| 热图读数是灰色 / `--` | 该像素探针 `Unknown`（没命中、法线退化、步数耗尽）——不是 0，也不是安全 |
| 分析命令传给的是 preset 还是文件？ | `[scene]` 两者都收；以 `.json` 结尾且文件存在才按场景文件加载，坏文件退出码 1 |
| 分析结果给自己的模型只有 4 个 material id | `material` 是笔画顺序号（底座 0，第 i 条布尔笔画 id=i+1；clay 不打标签；被埋住没露表面的笔画不会出现） |
| 导出的 STL 特别小/特别大 | 1 模型单位 = 1 mm，按 `validate` 的 scale hint 缩放（如 ×22.48） |
| 实时热图没有 material 着色 | SDL 实时查看器只有厚度与悬垂两个指标；material 着色用 CLI `heatmap … material` |
| 720p 帧率不高 | 交互中只有 320×180 预览，静止 150 ms 后才精化 1280×720；复杂笔画精化 100–200 ms |
| `view_v` / `twist` 字段 | 结构体里存在但未参与几何/序列化，属遗留声明（见 `docs/interface.md`） |
| 文档数字不一致 | 根 README 的旧章节仍写 232 checks；以仓库 6 节实测为准 |
