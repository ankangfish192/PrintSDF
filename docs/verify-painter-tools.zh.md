# 验收单：视图空间笔刷（B）/ 黏土轮廓 / X 轴对称

> 对应当前 `main`（commit `ebda43c` 起）。一共 4 层，从 30 秒到 5 分钟，全部可复现。
> GUI 部分需要你手动点（我这边会话启动不了窗口进程），命令行部分我可以保证数字。

---

## 第 0 层：构建（一次性，约 1 分钟）

```powershell
cd PrintSDF
cmake -B build -G Ninja -DCMAKE_CXX_COMPILER=g++ -DCMAKE_BUILD_TYPE=Release -DPRINTSDF_BUILD_VIEWER=ON
cmake --build build
```

**通过标准**：结尾出现 `Linking CXX executable printsdf_viewer.exe`，无 `error`。
如果之前构建过，直接 `cmake --build build` 即可。

---

## 第 1 层：命令行自检（30 秒，最硬的证据）

### 1.1 单元测试

```powershell
.\build\printsdf_tests.exe
```

**期望输出（最后两行）**：

```
136 checks, 0 failures
ALL TESTS PASSED
```

新增的断言覆盖：`Slab` 精确距离、四种 profile 高度关系、view-space pill 水密、view 与 surface 几何不同、五种手感两两可区分、`mirror_x` 只翻 x、对称件水密且包围盒对称、`space/view_w/symmetry` JSON 往返。

### 1.2 端到端自检

```powershell
.\build\printsdf_cli.exe selftest
```

**期望**：出现这一段且全 `[ok]`，最后一行 `selftest: PASS (0 failures)`

```
selftest: view-space brush, clay profiles, X symmetry
  [ok] slab outside distance
  [ok] slab inside distance
  [ok] slab is infinite in-plane
  [ok] profile raises the Lipschitz bound        (×4)
  [ok] dome pile is taller than the clay pile
  [ok] plateau pile is taller than the clay pile
  [ok] plateau is the tallest profile
  [ok] view-space pill stays watertight
  [ok] view-space pill is one component
  [ok] view-space and surface-space sweeps differ
  [ok] all five clay styles stay watertight
  [ok] clay differs from boolean / dome / plateau / spike differences
  [ok] mirror flips x / mirror keeps y
  [ok] symmetry flag round trips / mirrored strokes round trip
  [ok] mirrored pair stays watertight / symmetric in x
```

### 1.3 三张验收图（一条命令）

```powershell
.\build\printsdf_cli.exe painter-demo painter_ 96
```

**我这边跑出来的结果（你可以对数字，三角形数允许 ±2%）**：

```
  painter_view_space.ppm             tris  65260  volume 0.67659  bnd 0  nm 0  comps 2  closed yes
  profile boolean       volume 0.56812  closed yes
  profile clay          volume 0.57171  closed yes
  profile clay-dome     volume 0.57353  closed yes
  profile clay-plateau  volume 0.57467  closed yes
  profile clay-spike    volume 0.57485  closed yes
  painter_profiles.ppm               tris  82204  volume 0.61479  closed yes
  painter_symmetry.ppm               tris  80708  volume 0.96501  closed yes
painter-demo: PASS
```

**判定**：
- `painter-demo: PASS`；
- 三张图都是 `closed yes`、`bnd 0`；
- 五档 profile 的 `volume` **两两不同**（0.5681 / 0.5717 / 0.5735 / 0.5747 / 0.5749）。

三张图是 `painter_view_space.ppm` / `painter_profiles.ppm` / `painter_symmetry.ppm`，可以用仓库里的脚本转成 PNG 或直接和 `docs/painter-tools.png` 对照。

---

## 第 2 层：GUI 手动验收（约 3 分钟，逐键打勾）

```powershell
.\build\printsdf_viewer.exe
```

进雕刻模式：按 **`Tab`**。此时 HUD 第一行应类似：

```
SCULPT   Build(1)   shape ball(3)   feel boolean(4)   space surface(V)    r 0.14
```

### 2.1 B · 视图空间笔刷（`V`）

| 打勾 | 操作 | 应该看到 |
|---|---|---|
| ☐ | 按 `1` 选球，`Tab` 进雕刻 | HUD 含 `space surface(V)` |
| ☐ | 按 `3` 直到 HUD 显示 `shape pill` | `shape` 字段变成 `pill` |
| ☐ | 按 `]` 几下把半径调到 `r 0.22` 左右 | HUD 的 `r` 变化 |
| ☐ | **surface 模式**：在球正面横向拖一笔 | 得到一个**包在球面上**的圆头贴条（两端随曲面弯下去） |
| ☐ | 按 `V` | 提示 `brush space: view (screen-space / decal)`，HUD 变 `space view(V)` |
| ☐ | **view 模式**：在球另一处横向拖一笔 | 得到一个**深度恒定、像贴纸**的圆头贴片，边缘更平；它不会绕着球的曲率弯下去 |

**判定**：两笔形态肉眼可区分（surface 那笔贴着曲面弯，view 那笔是平的贴片）；HUD 的 `space` 字段在 `surface`/`view` 之间切换。

> 小技巧：如果两笔看起来差不多，把球换成**杯子/薄壳**（`4`、`5`）再试——曲率越大差别越明显。

### 2.2 黏土轮廓（`4`，五档）

| 打勾 | 操作 | 应该看到 |
|---|---|---|
| ☐ | 在平面感强的地方（按 `2` 选立方体，或用球也行），按 `4` 观察 HUD | `feel` 依次：`boolean` → `clay` → `clay-dome` → `clay-plateau` → `clay-spike` → 回到 `boolean` |
| ☐ | 每种手感各拖一笔（分开位置） | `boolean`：像贴一根管子；`clay/dome`：鼓起来但圆；`clay-plateau`：**顶部是平的**；`clay-spike`：**又窄又尖**一些 |
| ☐ | 对比时看侧面（右键拖动转视角） | 五条脊的高度/宽度明显不同 |

**判定**：`clay-plateau` 能明显看到平顶；`clay-spike` 比 dome 窄；五笔都能导出（`E` 后 HUD 显示 `closed=yes`）。

### 2.3 X 轴对称（`M`）

| 打勾 | 操作 | 应该看到 |
|---|---|---|
| ☐ | 按 `M` | 提示 `symmetry X ON (every stroke is mirrored)`，HUD 出现 `SYM-X(M)` |
| ☐ | 在球的**右侧**拖一笔 | 松手后提示 `stroke committed: N points -> 2 object(s), mirrored (...)`；HUD 的 `strokes` **一次 +2** |
| ☐ | 转视角看左右 | 左边自动出现**镜像**的一笔，形状完全对称 |
| ☐ | 按 `Z` 撤销一次 | **两笔同时消失**，`strokes` 一次 −2 |
| ☐ | 再按 `M` 关掉 | HUD 的 `SYM-X(M)` 消失，之后一笔只产生 1 个对象 |

**判定**：一次拖动 = 两个镜像对象；一次撤销 = 同时撤掉；HUD 的 `SYM-X(M)` 标记正确。

### 2.4 存读与导出（三个特性一起验）

| 打勾 | 操作 | 应该看到 |
|---|---|---|
| ☐ | 按 `S` | 提示 `saved scene.json` |
| ☐ | 打开 `scene.json`（记事本） | 顶层有 `"version": 5`、`"symmetry": 1`；笔画里有 `"space": 1`、`"view_w": [...]`、`"style": 4` 之类的字段 |
| ☐ | 按 `O` | 提示 `loaded scene.json`，画面恢复，HUD 的 `SYM-X(M)` 和 `space` 状态保持 |
| ☐ | 按 `E` | 提示 `exported out.obj/out.stl ... closed=yes, volume=...`；把 `out.obj` 拖进任意网格查看器，左右对称、贴片都在 |

**判定**：`scene.json` 里能看到 `symmetry` / `space` / `view_w`；读回后状态不丢；导出水密。

---

## 第 3 层：跨平台与 CI（可选，1 分钟）

| 打勾 | 命令 | 期望 |
|---|---|---|
| ☐ | `cmake --build build-msvc --config Release; .\build-msvc\Release\printsdf_tests.exe`（若你本机有 MSVC） | `136 checks, 0 failures` |
| ☐ | `git fetch origin; git log --oneline -1 origin/main` | 是 `ebda43c` 或更新的提交 |
| ☐ | 打开 <https://github.com/cici-lab/PrintSDF/actions> | 最新 run 的 **ubuntu-latest ✅ / windows-latest ✅**（我这边 run #14 已验证） |

---

## 一页汇总判定表

| 特性 | 命令行证据 | GUI 证据 | 通过标准 |
|---|---|---|---|
| **B 视图空间笔刷** | `view-space pill stays watertight`、`view-space and surface-space sweeps differ` | `V` 切换后 HUD 显示 `space view`，两笔形态不同 | 两笔可区分 + 导出水密 |
| **黏土轮廓** | 五档 `volume` 两两不同、`all five clay styles stay watertight` | `4` 循环五档，`plateau` 有平顶、`spike` 更窄 | 五种形态可区分 + 水密 |
| **X 轴对称** | `mirror flips x`、`mirrored pair is symmetric in x` | `M` 后一笔变两笔、`Z` 一次撤两笔 | 左右对称 + 一次撤销 |
| **存读** | `symmetry/space/view_w round trip` | `S` 后 `scene.json` 有对应字段，`O` 读回状态保持 | 字段存在且读回一致 |

---

## 出问题怎么排查

| 现象 | 原因 | 解决 |
|---|---|---|
| 按 `Tab` HUD 没变成 `SCULPT` | 窗口焦点不在查看器上 | 点一下窗口再按 |
| 按 `V` HUD 没变 | 不在雕刻模式（HUD 显示 `ORBIT`） | 先 `Tab` |
| 圆圈光标是**虚线** | 射线没打到模型 | 把鼠标移到模型上，或右键拖动转一下 |
| 拖了但没新笔画 | 起笔没落在表面上 | 同上；确认圆圈是实线再拖 |
| `4` 换手感看不出差别 | 半径太小/画得太短 | `]` 把半径调到 0.20，笔画拖长一点；或换 `plate` 形状 |
| `V` 后看不出区别 | 画在平面上（法线≈视线） | 画在球/杯子的**侧面**曲率大处 |
| `M` 后只有一笔 | 拖动落在对称面 x=0 附近 | 往 x≠0 的一侧画 |
| `E` 花了几秒 | 96³ 网格导出（约 1–3 秒） | 正常，HUD 会显示结果 |
| 想恢复初始 | — | `Z` 撤到干净，或 `X` 清空全部笔画 |

---

## 给报告用的截图建议

1. **B**：同一视角下，左 surface / 右 view 两笔的对比（或直接用 `docs/painter-tools.png` 第一格）；
2. **profile**：五档手感并排（`docs/painter-tools.png` 第二格 + `painter_profiles.ppm`）；
3. **symmetry**：`M` 前后各一张（`docs/painter-tools.png` 第三格）；
4. **存读**：`scene.json` 里 `"symmetry": 1` / `"space": 1` 的截图。
