# Part 2：神经隐式 SDF 与可制造性属性学习（W5）

本文记录 Part 2 的目标、数据、模型、结果与对 Part 3 / Part 4 的接口。Part 1 负责“记录
distance 与其它属性”，Part 2 负责“用深度学习把这些记录学成一个可查询的隐式场”，Part 3 用
它做实时热力图，Part 4 用它导出网格并切片验证。

## 1. 目标与边界

- **做**：DeepSDF 式隐式场，联合学习符号距离 `f(p)` 与 Part 1 记录的属性（法向壁厚
  `normal_exit`、`2|f|` 特征尺度、悬垂角、材质/来源 id），并给出可直接使用的运行时产物
  （TorchScript / ONNX / 64³ 烘焙体数据 / 逐顶点预测热力图 PLY）。
- **不做**：Part 3 的实时渲染器与 Part 4 的切片录屏；本文只提供它们需要的接口与实测精度。
- **不改变** Part 1 的冻结接口（`eval / grad / lipschitz / aabb / write_json`）。

## 2. 数据（来自 Part 1）

Part 1 的 `heatmap` 已经按顶点记录：`distance, material, source, nx,ny,nz, normal_exit,
normal_resolved, min_exit, medial_2f, tested, resolved, coverage, status, overhang_deg,
overhang_candidate, feature_radius`。Part 2 只增加一个 CLI 子命令，把同一份表**原样**写出，
再补上网络需要的体采样：

```powershell
.\build\Release\printsdf_cli.exe dataset exp\data\neural\p4_cup 4 96 60000 40000 1
#                                  prefix                        scene res uniform near seed
```

- `<prefix>_surface.csv`：与 `heatmap` 完全相同的列（复用 `write_heatmap_csv`，不会漂移）。
- `<prefix>_volume.csv`：`x,y,z,distance`，由三部分组成：
  均匀采样（AABB 外扩 30%，保证 marching cubes 的 padding 区域也见过符号）、
  精确落在网格顶点上的表面点、沿法向的高斯偏移点（σ=0.06）。
- `<prefix>_mesh.obj`：Part 1 的 surface-nets 网格（作为重建真值）。
- `<prefix>_dataset.json`：bounds、样本数、种子、耗时；`<prefix>_scene.json`：场景本身。

**场景集合（28 个，固定种子可复现）**：

| 家族 | 数量 | 说明 |
|---|---|---|
| preset | 6 | 球、盒、哑铃、杯、薄壳（切开）、桥 |
| union | 10 | 自定义底座：球+盒的 union / smooth union，参数随机但固定种子 |
| cavity | 4 | 盒减球，球完全在盒内 → 封闭空腔与薄壁 |
| sphere | 4 | 不同半径的球 |
| stroke | 4 | 球/盒/杯 + 真实布尔笔刷（材质 id > 0） |

总计 280 万体采样 + 96.2 万表面属性点；录制约 2 分钟（96³ 表面网格 + 5 方向测厚）。

## 3. 模型与训练

| 项 | 设置 |
|---|---|
| 结构 | 每场景 32 维隐码 + 6×256 MLP（SiLU）+ 4 阶 sin/cos 位置编码 |
| 输出 | `sdf`, `thickness`, `medial`, `overhang_cos`, `material_logits` |
| SDF 损失 | 平滑截断 L1：`delta*tanh(pred/delta)` vs `clamp(gt, ±delta)`，δ=0.1 |
| 属性损失 | 掩码 L1（thickness/medial/overhang 余弦）+ 交叉熵（material）；`unknown` 不算 0 |
| 符号损失 | `relu(0.02 − sign(gt)·pred)`，权重 0.1，防止远场乱翻符号 |
| 优化 | Adam，14k 步，每步 4 场景 ×（2048 体点 + 1024 表面点），余弦退火 |
| 硬件 | 单卡 RX 7900 XTX（ROCm torch 2.12），训练约 2.5 分钟 |

两个实现细节值得写进报告：

1. **不能用硬截断**。DeepSDF 的 `clamp(pred)` 在 band 外梯度为 0；AABB 大部分是空的，
   bias 一旦冲过 +δ 就永久卡住（实测所有预测≈0.27，loss 不降）。改成 `tanh` 饱和后恢复。
2. **远场必须给符号监督**。只做 band 监督时，marching cubes 会在网格边界附近产生多余
   零交叉，导出网格不封闭（初版 28 个场景只有 20 个 watertight）。加入符号 hinge 并把
   采样扩到 AABB 外 30% 后，28/28 watertight。

## 4. 结果（held-out 5% 点）

![训练曲线](p2-neural-training.png)

| 指标 | 均值 ± 标准差 | 说明 |
|---|---|---|
| 表面带 SDF MAE | **0.00204 ± 0.00067** 模型单位 | \|f\|<0.05 归一化带内 |
| 厚度相对误差 | **1.48% ± 1.61%** | 对 Part 1 `normal_exit`，单位 mm |
| 厚度绝对误差 | 0.0069 ± 0.0049 | 模型单位 |
| 悬垂角 MAE | **1.15° ± 0.84°** | 反余弦还原 |
| 材质分类 | 99.97% | 布尔笔刷 id |
| Chamfer（mean / p95） | **0.0056 / 0.0110** | 对 Part 1 surface-nets 网格 |
| 体积误差 | 0.37%（最大 4.4%） | MC 网格对解析网格 |
| 导出网格 watertight | **28/28** | trimesh 检查 |
| 符号一致率 | 90.5% ± 1.9% | 均匀体采样；远场只约束符号 |
| 推理吞吐 | **5.06 M 点/秒**（197.7 ms / 百万点） | 7900 XTX，含 5 个输出头 |

代表性场景：

| 场景 | 带内 SDF | 厚度误差 | Chamfer | 体积误差 | watertight |
|---|---|---|---|---|---|
| p2_box | 0.00187 | 0.49% | 0.0050 | −0.2% | 是 |
| p4_cup | 0.00160 | 1.33% | 0.0053 | +0.8% | 是 |
| p5_shell（0.05 薄壁） | 0.00168 | 3.73% | 0.0051 | +3.2% | 是 |
| p6_bridge（细腿） | 0.00286 | 4.62% | 0.0044 | +0.3% | 是 |
| s4_cup_carve（两笔） | 0.00304 | 7.11% | 0.0089 | +4.4% | 是 |

![厚度热力图：真值 vs 预测](p2-neural-heatmap.png)
![重建](p2-neural-reconstruction.png)
![隐码 PCA](p2-neural-latent.png)

注意：远场 `sdf` 的原始均值误差（约 0.64）**不是**可用精度指标——截断损失只约束表面带，
远场只要求符号正确；热力图、网格与切片都只看零等值面。报告里引用带内 MAE。

## 5. 对 Part 3 / Part 4 的接口

```python
from neural.infer import NeuralSDFModel, run_baked

model = NeuralSDFModel("exp/data/neural/model.pt")      # 自动用 cuda
out = model.query("p4_cup", pts_xyz_mm)                 # sdf/thickness/medial/overhang_deg/material

baked = run_baked("exp/data/neural/bake", "p4_cup")     # f/thickness/medial/overhang_cos/material/valid
                                                        # + axes/center/scale（归一化坐标）

verts, faces = model.mesh_scene("p4_cup", resolution=128)  # 模型单位，1 unit = 1 mm
```

- **Part 3（实时热力图）**：优先读 `bake/<scene>.npz`。64³ 体数据是规则网格，三线性采样比
  逐像素前向便宜；`valid`（\|f\|<0.1）标出表面带，带外属性头是外推、不要显示。需要更细
  网格时用 `NeuralSDFModel.query` 或 ONNX。
- **Part 4（导出/切片）**：`mesh_scene(...)` 直接给出 OBJ/STL 可写的顶点与面；`model.pt`
  存读一致（0 误差），`.ts`/`.onnx` 重载后与内存模型逐元素对齐（见下）。Part 4 的
  `validate` 可继续用 Part 1 的独立回读检查。
- **Windows 非 ASCII 路径**：libtorch / ONNX Runtime 用窄字符 fopen，本仓库路径含中文，
  因此 `.ts`/`.onnx` 必须用**相对路径**（相对仓库根）保存和加载；`neural/export.py`
  已强制这一点并给出明确报错。

## 6. 检验清单（Part 2 范围内）

```powershell
.\build\Release\printsdf_tests.exe        # 263 checks, 0 failures（含 dataset 写出检查）
python -m neural.run_all                  # 录制→训练→评估→导出，一条命令
```

| 检查 | 做法 | 结果 |
|---|---|---|
| 记录格式与 Part 1 一致 | 共享 `write_heatmap_csv`；单测断言表头 | 通过 |
| 数据确定性 | 场景目录固定种子 + CLI 采样种子 | 同参重跑同文件 |
| 存读有效 | 重新载入 `model.pt`，全部输出头对比 | max abs diff **0** |
| 导出网络正确 | TorchScript 重载 / ONNX Runtime 对比 | **0** / **8.8e-5** |
| 测厚是否标准 | 对 Part 1 的解析探针做 held-out 比较 | 均值 **1.48%**，最差 7.1% |
| 导出网格正确 | Chamfer + 体积 + trimesh watertight | **28/28** watertight，体积 ≤4.4% |
| STL 落盘回读 | 三个场景写出 STL，交 Part 1 `validate` 独立回读 | **3/3 PASS**（watertight / manifold / genus 0 / 单连通体） |

## 7. 局限

- **每场景一个隐码**，不是形状生成器；新场景需要用样本拟合隐码（可加 test-time 优化）。
- **远场无距离语义**：只保证表面带精度与全场符号；不要把它当保守距离场做球面追踪。
- **重建分辨率**：96³ dense grid + marching cubes；小于约 2 个网格单元的薄壁仍是转换极限
  （与 Part 1 的 E1 结论一致）。
- **拓扑不保证**：`s2_sphere_carve` 在 128³ 下的重建是 watertight 的，但 Euler = −2
  （多出 2 个手柄；解析网格 Euler = 2），体积 0.871 vs 0.873、Chamfer 0.0058。这是槽缝处
  的一格针孔，属于分辨率/相位极限；因此 STL 回读 PASS 的清单只取 genus-0 场景。
- **STL 焊接**：marching cubes 会给出近重合顶点，STL 落盘后按容差焊接会变成零面积三角形；
  导出前在 `extract_mesh` 里按 1e-5 焊接并剔除退化面，Part 1 的 `validate` 才不会误判。
- **训练集自造**：28 个场景都来自本项目 preset/笔刷，精度不能外推到任意 Thingi10K 网格。

## 8. 复现

```powershell
cmake -B build -G "Visual Studio 17 2022" -A x64 -DPRINTSDF_BUILD_VIEWER=ON
cmake --build build --config Release
python -m neural.run_all --steps 14000 --recon-res 96
```

产物在 `exp/data/neural/`（已 gitignore）：`model.pt`、`neural_sdf.ts`、`neural_sdf.onnx`、
`bake/*.npz`、`predicted/*`、`eval/metrics.{json,csv}`、`figures/*.png`、`p2_summary.json`。
