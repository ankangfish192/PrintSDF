import io, os, subprocess, zlib, struct
import pymupdf

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = os.path.join(ROOT, "story_out")
OUTDIR = os.path.join(ROOT, "docs", "demo")
TMP = os.path.join(OUTDIR, "_frames")
os.makedirs(OUTDIR, exist_ok=True)
os.makedirs(TMP, exist_ok=True)
for f in os.listdir(TMP):
    os.remove(os.path.join(TMP, f))

def read_ppm(path):
    data = open(path, "rb").read()
    idx, tokens = 0, []
    while len(tokens) < 4:
        while idx < len(data) and data[idx:idx + 1] in b" \t\r\n":
            idx += 1
        if data[idx:idx + 1] == b"#":
            while data[idx:idx + 1] not in (b"\n", b""):
                idx += 1
            continue
        start = idx
        while idx < len(data) and data[idx:idx + 1] not in b" \t\r\n":
            idx += 1
        tokens.append(data[start:idx])
    idx += 1
    w, h = int(tokens[1]), int(tokens[2])
    return w, h, data[idx: idx + w * h * 3]

def write_png(path, w, h, rgb):
    raw = bytearray()
    for y in range(h):
        raw.append(0)
        raw += rgb[y * w * 3:(y + 1) * w * 3]
    def chunk(tag, body):
        return struct.pack(">I", len(body)) + tag + body + struct.pack(">I", zlib.crc32(tag + body) & 0xFFFFFFFF)
    png = b"\x89PNG\r\n\x1a\n"
    png += chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
    png += chunk(b"IDAT", zlib.compress(bytes(raw), 6))
    png += chunk(b"IEND", b"")
    open(path, "wb").write(png)

# captions
caps = {}
for line in io.open(os.path.join(SRC, "story_captions.txt"), encoding="utf-8").read().splitlines():
    if "|" in line:
        k, v = line.split("|", 1)
        caps[int(k)] = v

frames = sorted(f for f in os.listdir(SRC) if f.startswith("frame_") and f.endswith(".ppm"))
print("frames:", len(frames))

W, H = 1280, 960
BAR = 96
png_paths = []
doc_book = pymupdf.open()

for i, name in enumerate(frames):
    idx = int(name.split("_")[1].split(".")[0])
    w, h, rgb = read_ppm(os.path.join(SRC, name))
    raw_png = os.path.join(TMP, "raw_%03d.png" % i)
    write_png(raw_png, w, h, rgb)

    page = doc_book.new_page(width=W, height=H)
    img_rect = pymupdf.Rect(0, 0, W, H - BAR)
    page.insert_image(img_rect, filename=raw_png, keep_proportion=False)
    page.draw_rect(pymupdf.Rect(0, H - BAR, W, H), color=None, fill=(0.09, 0.13, 0.19))
    page.insert_text((28, H - BAR + 34), "PrintSDF  |  full loop: sculpt -> save -> export -> reload",
                     fontsize=13, fontname="helv", color=(0.62, 0.72, 0.85))
    caption = caps.get(idx, "")
    page.insert_text((28, H - BAR + 66), caption, fontsize=19, fontname="helv",
                     color=(1.0, 1.0, 1.0))
    page.insert_text((W - 120, H - BAR + 34), "%d / %d" % (i + 1, len(frames)), fontsize=12,
                     fontname="helv", color=(0.62, 0.72, 0.85))

    out_png = os.path.join(TMP, "frame_%03d.png" % i)
    page.get_pixmap(dpi=72).save(out_png)  # 1 pt = 1 px
    png_paths.append(out_png)

# video: 2 seconds per step
mp4 = os.path.join(OUTDIR, "story.mp4")
cmd = [
    "ffmpeg", "-y", "-loglevel", "error",
    "-framerate", "1/2", "-i", os.path.join(TMP, "frame_%03d.png"),
    "-vf", "fps=25,format=yuv420p", "-c:v", "libx264", "-crf", "20",
    "-movflags", "+faststart", mp4,
]
print("ffmpeg:", " ".join(cmd))
subprocess.run(cmd, check=True)
print("wrote", mp4, os.path.getsize(mp4), "bytes")

# storyboard PDF + PNG (3 x 4)
doc = pymupdf.open()
page = doc.new_page(width=1200, height=1300)
page.insert_text((24, 30), "PrintSDF - end-to-end demo: sculpt -> save -> export -> reload",
                 fontsize=17, fontname="helv", color=(0.11, 0.23, 0.37))
page.insert_text((24, 48),
                 "Twelve real steps of one session. Frames rendered by the CPU reference renderer; the save/export/reload lines are the actual files.",
                 fontsize=8.5, fontname="helv", color=(0.35, 0.40, 0.46))
cell_w, cell_h = 372, 279
for i, png in enumerate(png_paths):
    col, row = i % 3, i // 3
    x = 24 + col * (cell_w + 12)
    y = 66 + row * (cell_h + 40)
    page.insert_image(pymupdf.Rect(x, y, x + cell_w, y + cell_h), filename=png, keep_proportion=False)
    page.insert_text((x, y + cell_h + 13), caps.get(i, ""), fontsize=7.6, fontname="helv",
                     color=(0.20, 0.28, 0.38))
board_png = os.path.join(OUTDIR, "storyboard.png")
page.get_pixmap(dpi=150).save(board_png)
print("wrote", board_png, os.path.getsize(board_png), "bytes")
