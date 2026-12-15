# PrintSDF 验收复测

[验收记录与演示](../../docs/qa/2026-12-13/) · [主线集成复测](../../docs/qa/2026-12-15/) · 以下命令在仓库根目录执行。

## 六个预设的导出回读

在 Windows 上使用 VS 2022 和 CMake。主线基准为 `04d11a5`，本分支含网格修补和回归测试。

```powershell
cmake -S . -B build-qa -G "Visual Studio 17 2022" -A x64 -DPRINTSDF_BUILD_VIEWER=OFF
cmake --build build-qa --config Release --parallel 4
ctest --test-dir build-qa -C Release --output-on-failure
$cli = '.\build-qa\Release\printsdf_cli.exe'
foreach ($id in 1,2,3,4,5,6) {
    foreach ($fmt in 'stl','obj') {
        & $cli export "build-qa/p$id.$fmt" 128 $id
        & $cli validate "build-qa/p$id.$fmt"
    }
}
py -3.11 scripts\validate-with-trimesh.py build-qa\p5.stl build-qa\p5.obj
```

最后一行使用独立的 trimesh 校验器。5 号原始版本会报告 6 个退化面，修补后应为 0。

## 存读前后逐字节比较

在包含主线 `5cf62cc` 的版本中，先按上文构建。每次运行请指定一个新目录，保留失败记录。脚本只使用 Python 3.11 标准库。

```powershell
py -3.11 exp\print_qa\roundtrip.py .\build-qa\Release\printsdf_cli.exe out\roundtrip
```

覆盖六个预设和九笔雕刻场景。每个场景在新进程中重开，以 128³ 重新导出 STL、OBJ，分别回读校验并比较 SHA-256。结果见 `roundtrip.csv` 和 `commands.log`。哈希只在同一构建、同一机器上比较。

## 同高度切片对照

在 PrusaSlicer 2.9.7 中使用相同配置、缩放、朝向和摆放生成两份明文 G-code，并在命令中如实记录共同缩放与 X 轴旋转。工具只读取本机文件，依赖 Python 3.11 标准库。

```powershell
py -3.11 exp\print_qa\pair_review.py before.gcode after.gcode out\pair --label "薄壳对照" --scale 30 --xdeg 0
```

用浏览器打开 `out/pair/compare.html`。同目录的 `z.csv` 记录每层挤出和轮廓段数，`pair.json` 记录估计耗时、用料和文件哈希。运行时请勿使用 `-O`。脚本针对本轮单喷嘴、绝对挤出、关闭支撑的固定配置，核对两份文件的配置块，排除空移、裙边和回抽。方向与缩放为人工记录。配置不同或切片为空的情况需单独记录。坐标或线段次序有变化时应检查实际路径，不能据此直接判断修复成功。

## 球壳法向测厚

本轮集成版已包含测厚接口。用以下命令直接测试当前检出版本。

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release --target printsdf_core --parallel 4
.\exp\print_qa\measure.ps1 -Repo . -OutDir .\out\thickness-current
```

若要复测 12 月 13 日的原始分析分支 `3d84eac`，以下示例假设它位于同级的 PrintSDF-attributes 目录。

```powershell
cmake -S ..\PrintSDF-attributes -B ..\PrintSDF-attributes\build -G "Visual Studio 17 2022" -A x64 -DPRINTSDF_BUILD_VIEWER=OFF
cmake --build ..\PrintSDF-attributes\build --config Release --parallel 4
.\exp\print_qa\measure.ps1 -Repo ..\PrintSDF-attributes
```

结果写入 `out/thickness`。完整球壳按 JSON 的半径 0.60 和 0.57 构建。CLI 5 号使用半径 0.60 和 0.55 的开口半球。确定性采样覆盖内外壁，每面各 512 点，另以 0.021 的探测上限验证未知状态。
