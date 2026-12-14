# PrintSDF · SDL3 表面检查器

## 先看薄壳，再看桥底

Mac arm64 包解压后，双击 `Start.command`，或在终端切到包目录执行 `./PrintSDF`。启动脚本将工作目录设为解压目录。仅供本地测试，未公证，不能推断其他机器上 Gatekeeper 的放行结果。程序直接显示原生 SDF，不需要先导出 OBJ。

1. 启动为普通球体。按 `5`、`T`，指向薄壳外壁（例如窗口宽度一半、高度约七成的位置）。约 `0.05 u` 的壁厚低于 `0.06 u`，红色表示候选风险。按两次 `-`，阈值变为 `0.04 u`，同一点变色但读数不变。`=` 调回。`u` 是模型单位，不是毫米。
2. 按 `4` 看杯子。`Tab` 进入雕刻，`2` 挖、`1` 加，左键按住慢拖，观察轮廓、数值、颜色同步改变。`Z` 撤销，`Ctrl+Y` 重做。孔洞后露出的背景不是零壁厚。`Tab` 回浏览。
3. 按 `6` 后再按 `T` 看悬垂。按住左键向上拖，从桥底看，底面约 180°，桥面约 0°。风险条件为法线与世界 +Y 夹角严格大于 `90° + α`，初始 α=45°，`-` / `=` 每次调整 5°。`N` 恢复普通着色。

## 操作

- 浏览：`0` 自定义组合体（`B` 切换组合方式）；`1–6` 球、盒、哑铃、杯、薄壳、桥。切换模型清空笔画，可撤销。左拖旋转，滚轮或触控板缩放。雕刻模式下用右键/中键拖动旋转。可调整窗口，黑边不落笔。
- `Tab` 锁定雕刻，或按住空格临时雕刻；`Ctrl` 在起笔时反向。`3` 形状，`4` 手感，`[` `]` 半径，`,` `.` 融合强度，`V` 视图/表面空间，`M` 关于 X=0 镜像，`X` 清除。拖动采样锚定起笔前表面，避免连续堆高；离窗或失焦取消当前笔画。`Esc` 先取消笔画，无笔画时退出。`H` 帮助。Win32 专用 `D` 调试笔画不迁移，改用自动回放。
- `S` 保存当前目录 `scene.json`，`O` 打开该文件，`E` 同步导出 `out.obj`、`out.stl`。同名文件再次按原键确认替换，先备份重要模型。读写结果见左下角。场景沿用 v4 格式，保存精度由既有序列化器决定；相机、热图、临时笔画不写入文件。
- 窗口底部有可点击的按钮工具栏：预设 `1`–`6`、`T` 热图、`-`/`+` 阈值、`Tab` 雕刻、`M` 镜像、`Z` 撤销、`Ctrl+Y` 重做、`S` 保存、`O` 打开、`E` 导出、`I` 导入、`H` 帮助，点击等价于按键；预设按钮在雕刻模式下先退出雕刻再切换场景。验收回放会通过真实 SDL 队列点击这些按钮做回归。
- `I` 导入外部模型（三角面 OBJ / 二进制 STL）：网格多线程体素化为符号距离场（BVH 最近点 + 射线奇偶定符号），归一化到预设工作体积（居中，最长边 1.15），热图、探针、雕刻、STL/OBJ 导出全部照常工作；`Z` 撤销导入，预设键 `1`–`6` 丢弃导入。`S` 保存的场景记录网格路径，`O` 载入时自动重新转换。非水密网格可能有个别符号误差。
- 触控板旋转：雕刻模式下 **Alt + 左键拖动** 即旋转视角（等价右键拖动）；浏览模式左键拖动本来就是旋转。滚轮缩放。
- 交互时 `Preview` 使用 320×180，放开后静止约 150 ms 再计算 `Refined` 1280×720。悬停读取所显示帧的同一采样点。色带采用 Oklab 感知均匀插值，安全区向阈值非线性拉伸并在阈值风险侧做窄带平滑过渡（二值 `risky()` 判定与计数不变）；色条按阈值固定，灰色 Unknown 表示法向退化、未进实体、未找到出口、步数耗尽等情况，`--` 为未命中。壁厚是沿内法线到第一次出实体的距离，不是全局最小厚度；悬垂不等于一定无法打印。算法适配自本项目 `3d84eac61a91b61e16c888b29f6614937f0be153` 的 `src/core/analysis.cpp`、`src/render/heatmap.cpp`。精化最多 128 步、4 u，预览 64 步；复杂笔画会拖慢 CPU 路径。

## 源码构建与复查

C++17、CMake ≥3.20。启用新目标才依赖 SDL。显式允许下载时用 SHA-256 校验固定 SDL3 3.4.22 发行包；也可传 `-DCMAKE_PREFIX_PATH=/path/to/installed` 或 `-DFETCHCONTENT_SOURCE_DIR_SDL3=/path/to/verified/source` 替代下载选项。Linux 开发包见 `.github/workflows/ci.yml`。Windows 旧程序仍为 `printsdf_viewer`，热图请运行新目标。静态链接优先；如系统仅提供动态包需在运行时提供对应库。

```sh
cmake -S . -B build-portable -DCMAKE_BUILD_TYPE=Release -DPRINTSDF_BUILD_SDL_VIEWER=ON -DPRINTSDF_FETCH_SDL3=ON
cmake --build build-portable --config Release --parallel 4
ctest --test-dir build-portable -C Release --output-on-failure --no-tests=error
./build-portable/printsdf_viewer_sdl
```

Windows 多配置下可执行文件为 `build-portable/Release/printsdf_viewer_sdl.exe`。关闭新选项并在新目录重配即可回退，默认不联网。

```sh
BIN=./build-portable/printsdf_viewer_sdl
$BIN --smoke
$BIN --replay acceptance --output out/new-run/frames
python3 exp/bench_viewer.py --viewer "$BIN" --output out/new-run/bench
```

使用空输出目录和真实桌面。回放包含 SDL 队列键鼠事件、实际呈现读回 BMP、无 UI 的 PPM、镜像雕刻、连续加材、撤销/重做、重载、缩放、窗口调整与关闭。基准是可复现的连续相机拖动，无随机输入，8 个渲染线程、60 Hz 输入轨迹；每个场景×模式×采样档各三次，每次预热 2 秒、记录 10 秒，另测松手精化。仅算新的已呈现版本；CSV 区分合并、精确版本延迟与合并至下一版的延迟。耗时约 11–13 分钟，不代表任意雕刻复杂度。`scripts/verify_viewer.py --check-local out/viewer-v1` 检查本机完整证据，`--check-evidence` 另要求同指纹独立审查。缺少独立审查时不能判通过。

## 维护者交接

- **计量**：`probe(node, p, n, options, quick)` 接收同一场景上的命中点与外法线。`Thickness` 的 `value` 是沿内法线的首次出表面距离（模型单位）；`Overhang` 的 `value` 是相对 `+Y` 的角度（度）。`Quality::Miss` 为背景，其余非 `Valid` 状态为未知。只对有效值应用 `risky()`；恰等于阈值不算风险。
- **渲染**：`render_cpu_threaded(...)` 调用期间，场景、可选保守包围盒和取消标记必须有效；调用方提供 `width * height * 3` 字节 RGB 缓冲，并可提供 `width * height` 个 `Sample`。`RenderStats::field_evaluations` 只记主射线 `eval()` 次数，不含测厚探测或求法线，不能用它单独比较测厚工作量。
- **窗口与线程**：`src/viewer/app.cpp` 处理 SDL 事件，在主线程呈现并读取悬停。`Scheduler::submit()` 替换待算任务，`take()` 取回已完成的 `Frame`；使用版本号保证回放等待正确的帧。不要在后台线程调用窗口 API，也不要显示已取消的部分帧。
- **对照测试**：`surface_probe` 检查解析几何和未知值；`heat_render` 检查像素、颜色与线程结果；`viewer_state` 检查交互状态与读写；`frame_scheduler` 检查取消和精化；`mesh_field` 检查导入网格的距离场（符号、度量、JSON 往返）。Windows 要同时构建 `printsdf_viewer` 和 `printsdf_viewer_sdl`；运行热图回放时使用后者。
- **性能收尾**：先看 Windows 实测，再决定是否改 CPU 渲染。用 `bench/summary.json` 中 `native=1, scene=4, mode=1` 的三组帧率和 30 FPS 对比；不要把 320×180 预览帧率算作原生 720p。公开提交不包含构建目录、生成的帧、私有工作计划或运行日志；验证记录需对应实际测试的源码快照。
