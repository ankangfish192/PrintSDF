"""Save, reopen in separate processes and compare both mesh formats at 128³."""

import argparse
import csv
import hashlib
import json
import subprocess
from pathlib import Path


def sha256(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("cli", type=Path, help="path to printsdf_cli")
    parser.add_argument("output", type=Path, help="new directory for this run")
    args = parser.parse_args()
    cli = args.cli.resolve(strict=True)
    out = args.output.resolve()
    out.mkdir(parents=True, exist_ok=False)

    with (out / "commands.log").open("wb") as log, (out / "roundtrip.csv").open(
        "w", newline="", encoding="utf-8"
    ) as table:
        def run(*command):
            cmd = [str(arg) for arg in command]
            log.write(("$ printsdf_cli " + " ".join(cmd) + "\n").encode())
            log.flush()
            subprocess.run([cli, *cmd], cwd=out, stdout=log, stderr=subprocess.STDOUT, check=True)

        rows = csv.writer(table)
        rows.writerow(["case", "format", "original_sha256", "reopened_sha256", "identical"])
        mismatches = []
        for key in ["1", "2", "3", "4", "5", "6", "story"]:
            if key == "story":
                run("story", "story", 128, 320, 240)
                scene = "story/scene.json"
                data = json.loads((out / scene).read_text(encoding="utf-8"))
                if len(data["strokes"]) != 9 or data["symmetry"] != 1:
                    raise ValueError("Expected nine strokes with symmetry enabled")
            else:
                scene = f"p{key}.json"
                run("save", scene, key)
                if json.loads((out / scene).read_text(encoding="utf-8"))["preset"] != int(key):
                    raise ValueError(f"Wrong preset in {scene}")
            run("load", scene)
            for fmt in ("stl", "obj"):
                original = f"story/out.{fmt}" if key == "story" else f"p{key}.{fmt}"
                if key != "story":
                    run("export", original, 128, key)
                reopened = f"reopened-{key}.{fmt}"
                run("export", reopened, 128, scene)
                run("validate", original)
                run("validate", reopened)
                a, b = sha256(out / original), sha256(out / reopened)
                rows.writerow([key, fmt, a, b, a == b])
                table.flush()
                if a != b:
                    mismatches.append(original)
    if mismatches:
        raise SystemExit(f"Mesh changed after reload: {', '.join(mismatches)}")
    print("PASS: 14 mesh pairs validated and byte-identical")


if __name__ == "__main__":
    main()
