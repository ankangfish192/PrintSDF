# End-to-end demo (sculpt -> save -> export -> reload)

Files in this folder:

| File | What it is |
|---|---|
| `story.mp4` | 24 s captioned video, 1280x960. Twelve real steps of one session. |
| `storyboard.png` | The same twelve steps as a contact sheet (for slides / the report). |
| `scene.json` | The scene saved at step 10 (JSON v5, 9 strokes, symmetry on). |

The video is rendered by the same CPU reference renderer as the viewer: every frame is the actual
model state at that step, and the numbers in the captions (file size, triangle count, watertight
status, volume) come from the run itself, not from hand-written text.

Steps shown:

1. start: sphere base
2. Tab -> sculpt, one continuous drag = one stroke
3. a second stroke on the other side
4. Ctrl + drag = carve a groove
5. key `3` -> plate cross-section (flat chisel band)
6. key `V` -> view space, pill (screen-space decal)
7. key `4` -> clay-dome pile
8. key `4` again -> clay-plateau pile
9. key `M` -> X symmetry: one drag, both sides
10. key `S` -> `scene.json` saved
11. key `E` -> `out.obj` + `out.stl` exported (watertight report)
12. key `O` -> reloaded and re-rendered (round trip)

## Regenerate it

```powershell
cd PrintSDF
cmake --build build
.\build\printsdf_cli.exe story story_out 128 720 540     # 12 frames + scene.json + out.obj/out.stl
python scripts/make-story-video.py                          # frames -> docs/demo/story.mp4 + storyboard.png
```

`story` prints the export report and ends with `story: PASS (sculpt -> save -> export -> reload)`.

Expected run (128^3 export):

```
story: 12 frames in story_out
  save   story_out/scene.json : ok
  export story_out/out.obj : ok   (132320 triangles, closed yes, volume 0.94264)
  reload story_out/scene.json : ok (9 strokes)
story: PASS (sculpt -> save -> export -> reload)
```

## Note for the report / defence

The GUI window cannot be screen-captured in the environment where this demo was generated, so the
video is assembled from frames rendered by the same engine at each step. For a live demonstration,
run `printsdf_viewer.exe` and reproduce steps 1-12 with the keys listed above (see
`docs/verify-painter-tools.zh.md` for the acceptance script).
