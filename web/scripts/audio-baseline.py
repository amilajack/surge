#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Record untouched Surge once or check Vector's default output byte for byte."""
import argparse
import array
import hashlib
import json
from pathlib import Path
import subprocess
import tempfile

UPSTREAM = "d878e3662fe1e36eb121806015e2fea37bf4db95"
PATCHES = ("FM2", "Saw", "Modern", "Sine", "Wavetable")
RATES = (44100, 48000)
SEED = 1592614637


def render(executable, patch, rate, output):
    subprocess.run([executable, "--storage-seed", str(SEED), "resources/data",
                    patch, str(rate), output], check=True)
    data = output.read_bytes()
    if len(data) != 3 * rate * 8 or not any(array.array("f", data)):
        raise ValueError(f"Silent or truncated capture for {patch}")
    return data


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("mode", choices=("record", "check"))
    parser.add_argument("directory", type=Path)
    parser.add_argument("--engine", type=Path, default=Path(
        "build-reference/src/surge-web/surge-engine-reference"))
    args = parser.parse_args()
    if args.mode == "record":
        revision = subprocess.check_output(["git", "rev-parse", "HEAD"], text=True).strip()
        if revision != UPSTREAM or subprocess.call(["git", "diff", "--quiet", "HEAD"]):
            parser.error("Record from a clean checkout of " + UPSTREAM)
        args.directory.mkdir(parents=True, exist_ok=False)
    results = {"source": UPSTREAM, "storageSeed": SEED, "note": 60, "velocity": 100,
               "gateSeconds": 1, "durationSeconds": 3, "stereoFloat32": {}}
    with tempfile.TemporaryDirectory() as temp:
        for name in PATCHES:
            patch = Path(f"resources/data/patches_factory/Templates/Init {name}.fxp")
            for rate in RATES:
                filename = f"{name}-{rate}.f32"
                target = args.directory / filename
                capture = Path(temp) / filename
                data = render(args.engine, patch, rate, capture)
                if args.mode == "record":
                    if render(args.engine, patch, rate, capture) != data:
                        raise ValueError("Non-repeatable capture " + filename)
                    target.write_bytes(data)
                elif data != target.read_bytes():
                    raise ValueError("Audio mismatch " + filename)
                results["stereoFloat32"][filename] = hashlib.sha256(data).hexdigest()
                print(args.mode, filename, flush=True)
    manifest = args.directory / "manifest.json"
    if args.mode == "record":
        manifest.write_text(json.dumps(results, indent=2) + "\n")
    elif results != json.loads(manifest.read_text()):
        raise ValueError("Capture manifest mismatch")


if __name__ == "__main__":
    main()
