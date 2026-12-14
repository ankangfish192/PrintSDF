# Part 2 — a neural implicit SDF with manufacturability attributes

Part 1 records, for an edited scene, the signed distance **and** the manufacturability
attributes (material/source, normals, directional wall thickness, overhang, feature radius).
Part 2 learns those recordings: a DeepSDF-style auto-decoder represents each scene with a
latent code and predicts, for any 3D point,

| output | meaning | unit |
|---|---|---|
| `sdf` | signed distance (same sign convention as `eval`) | model units, 1 unit = 1 mm |
| `thickness` | first exit along the inward normal (`normal_exit`) | model units |
| `medial` | `2*max|f|` medial estimate / local feature diameter | model units |
| `overhang_cos` | cosine of the angle between the normal and +Y | cosine (convert with `acos`) |
| `material` | owning object id (boolean-stroke tags) | class index |

The point of the learned field is that part 3 can render a *real-time heatmap* by sampling it
(baked `64^3` volumes are produced for exactly that) and part 4 can export and slice a mesh
extracted from the neural zero level set.

## Quick start

```powershell
# 1. build the C++ tool (the recorder is a CLI subcommand)
cmake -B build -G "Visual Studio 17 2022" -A x64 -DPRINTSDF_BUILD_VIEWER=ON
cmake --build build --config Release

# 2. record -> train -> evaluate -> export, one command (about 4-6 minutes on the RX 7900 XTX)
python -m neural.run_all

# shorter run for a smoke test
python -m neural.run_all --steps 600 --recon-res 48
```

Generated files (all under `exp/data/neural/`, git-ignored):

```
scenes/*.json                 28 scene catalogue (6 presets, 18 parametric, 4 sculpted)
<stem>_surface.csv            part-1 heatmap columns, one row per surface vertex
<stem>_volume.csv             x,y,z,distance  (uniform + on-surface + near-surface)
<stem>_mesh.obj               analytic surface-nets mesh (ground truth for reconstruction)
model.pt                      checkpoint: weights, latents, scene table, history
neural_sdf.ts / .onnx         TorchScript / ONNX runtimes (parity checked on reload)
bake/<stem>.npz               64^3 attribute volumes for the real-time viewer
predicted/<stem>_thickness.*  per-vertex predicted thickness (PLY + CSV + summary)
eval/metrics.{json,csv}       acceptance numbers per scene and aggregate
figures/*.png                 training curves, heatmaps, latent map, reconstructions
p2_summary.json               one-file summary (model, throughput, aggregate metrics)
```

## Dependencies

`torch` (ROCm build on the team machine), `numpy`, `pandas`, `scipy`, `scikit-image`,
`scikit-learn`, `matplotlib`, `trimesh`, `onnxruntime`. All are already installed globally; do
not create a virtualenv for this part - it would hide the ROCm torch build.

## Recording (`printsdf_cli dataset`)

Part 1 already writes the per-vertex attribute CSV from `heatmap`. Part 2 adds one command that
writes the same CSV **plus** the volume samples a neural field needs:

```powershell
.\build\Release\printsdf_cli.exe dataset exp\data\neural\p4_cup 4 96 60000 40000 1
#                                  prefix                        scene res uniform near  seed
# scene = 1..6 preset, 0 = custom base, or a path to scene.json
```

`_surface.csv` is byte-for-byte the part-1 column set (so the analysis code and the loader
cannot drift apart), and `_volume.csv` holds `eval(p)` at uniform, on-surface and
near-surface points. Everything is deterministic for a fixed seed.

## Model and training

* MLP `6 x 256`, SiLU, 4 octaves of sin/cos positional encoding, one 32-D latent per scene.
* SDF loss: smoothly clamped L1 (`delta * tanh(pred/delta)` vs `clamp(target, +-delta)`).
  The hard clamp has zero gradient outside the band; with a mostly-empty AABB the prediction
  ran away to ~0.27 and froze, so the saturating form keeps the gradient alive.
* Attribute heads: masked L1 for thickness / medial / overhang-cosine, cross-entropy for
  material. `unknown` values from part 1 are masked out, never zeroed.
* 14k Adam steps, 4 scenes per step, 2048 SDF + 1024 surface points per step, cosine schedule.
  On the ROCm build this is ~2-3 minutes; the target device is a plain `torch` import.

Measured on 28 scenes (held-out 5% of each): surface-band SDF MAE **0.00204** model units,
wall thickness **1.48%** mean relative error, overhang **1.15°**, material **99.97%**,
chamfer mean **0.0056**, **28/28** watertight reconstructions, **5.06 M** point queries/s on an
RX 7900 XTX. The full evidence table is in `docs/p2-neural-sdf.zh.md`.

## Runtime API (for part 3 and part 4)

```python
from neural.infer import NeuralSDFModel, run_baked

model = NeuralSDFModel("exp/data/neural/model.pt")        # cuda if available
out = model.query("p4_cup", points_xyz_mm)                # (N,3) -> sdf/thickness/overhang/material

baked = run_baked("exp/data/neural/bake", "p4_cup")       # f, thickness, medial, overhang_cos,
                                                          # material, valid mask, axes/center/scale

verts, faces = model.mesh_scene("p4_cup", resolution=128) # model units, for STL/OBJ + slicer
```

Or from the shell:

```powershell
python -m neural.export_mesh --scene p4_cup --out exp/data/neural/exports/p4_cup.stl
.\build\Release\printsdf_cli.exe validate exp\data\neural\exports\p4_cup.stl   # PASS
```

* **Part 3 (real-time heatmap):** load `bake/<scene>.npz`; the arrays are on a regular grid in
  normalised coordinates (`axes`, `center`, `scale` are stored), `valid` marks the surface band.
  Trilinear sampling of a 64^3 volume is cheaper than one network forward per pixel; the ONNX
  graph is there if per-pixel inference is preferred.
* **Part 4 (export + slicing):** `mesh_scene(...)` returns a marching-cubes mesh in model units
  (1 unit = 1 mm, as part 1); the checkpoint survives `torch.save`/`torch.load` unchanged, and
  ONNX/TorchScript reloads are verified against the live model.

## Verification (part of the final checklist)

| check | how | expected |
|---|---|---|
| recording is the part-1 format | `write_heatmap_csv` is shared by `heatmap` and `dataset` | identical header |
| determinism | fixed catalogue seed + CLI sample seed | same CSV for a rerun |
| checkpoint round trip | reload `model.pt`, compare all heads on probes | max abs diff 0 |
| TorchScript / ONNX | reload and compare against the in-memory model | max abs diff < 1e-5 / 2e-4 |
| thickness standard | predicted vs part-1 `normal_exit` on held-out vertices | reported % error |
| reconstruction | chamfer vs analytic surface-nets mesh, volume error, watertight | reported per scene |
| exported mesh | write STL, `printsdf_cli validate` re-reads it from disk | 3/3 PASS (genus-0 scenes) |

## Limitations

* The model is a per-scene auto-decoder, not a shape-space generator: a new scene needs a
  latent fitted to its samples (the `latents` table is the scene identity).
* Attribute heads are only supervised in the surface band; far from the surface they are
  extrapolation and should be ignored (the `valid` mask in the baked volume does that).
* The neural mesh is a 96^3-128^3 reconstruction; thin walls below ~2 grid cells are still the
  conversion limit part 1 already documents.
