"""Build and validate the SnowFrame ESP32-S3 payload without touching a device."""

import argparse
import json
from hashlib import sha256
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
PARTITION_SHA = "1c8a30406df79212afa0389474010cef22db907f462ce7c6e0174a9537ade00d"
APP_BYTES = 0x8E0000


def check_assets(main):
    """Catch missing binaries and LF conversions before invoking the toolchain."""
    for name, filename in [("close", "GGCLOSE.BIN"), ("wide", "GGINSTALL.BIN"), ("meili", "MEILI30.BIN")]:
        public = "GGWIDE.BIN" if name == "wide" else filename
        if (ROOT/public).read_bytes() != (main/filename).read_bytes():
            raise ValueError(f"Public scene and board assets differ: {public}")
        meta = (main / f"{name}_meta.h").read_text(encoding="utf-8")
        size = re.search(rf"{name}Size\s*=\s*(\d+)", meta)
        digest = re.search(rf"{name}SHA\[32\]\s*=\s*\{{([^}}]+)\}}", meta)
        data = (main / filename).read_bytes()
        if not (size and digest and int(size[1]) == len(data)
                and bytes(map(int, digest[1].split(","))) == sha256(data).digest()):
            raise ValueError(f"{filename} does not match {name}_meta.h")


def external_packs(main):
    """Resolve the public allowlist only. Never enumerate a personal TF card."""
    base = ROOT / "scenes"
    header = (main / "everest_meta.h").read_text(encoding="utf-8")
    rows = json.loads((base / "worlds.json").read_text(encoding="utf-8"))
    if [v["scene"] for v in rows] != list(range(4, 32)):
        raise ValueError("Expected world views 04..31")
    for filename, source in (("GRCLOSE.BIN", "GGCLOSE.BIN"), ("GRWIDE.BIN", "GGINSTALL.BIN")):
        data = (base / filename).read_bytes()
        if data != (main / source).read_bytes():
            raise ValueError(f"Card and renderer assets differ: {filename}")
        yield filename, data
    for row in rows:
        name = f"W{row['scene']:02d}.BIN"
        data = (base / name).read_bytes()
        digest = sha256(data)
        signature = "{" + ",".join(map(str, digest.digest())) + "}}, // " + str(row["scene"]) + " " + row["id"]
        if not (name == row["filename"] and row["size"] == len(data) and
                digest.hexdigest() == row["sha256"] and signature in header):
            raise ValueError(f"Invalid public TF scene: {name}")
        yield name, data


def check_image(data, limit, name):
    # ESP image header: magic, DIO, 16 MB / 80 MHz, chip ID 9, appended SHA-256.
    if not (56 <= len(data) <= limit and data[0] == 0xE9
            and data[2:4] == b"\x02\x4f" and data[12:14] == b"\x09\x00"
            and data[23] == 1 and sha256(data[:-32]).digest() == data[-32:]):
        raise ValueError(f"Unexpected image type, size or checksum: {name}")


def build(work, jobs):
    source = work / "board"
    shutil.copytree(ROOT / "board", source, ignore=shutil.ignore_patterns(
        ".pio", ".vscode", "build", "sdkconfig", "sdkconfig.*.old", "sdkconfig.gongga"))
    check_assets(source / "main")
    packs = list(external_packs(source / "main"))
    if any(p.name.lower().startswith(("namr", "namcha.bin", "namcha_preview.inc")) for p in source.rglob("*")):
        raise ValueError("Remove private scene resources before a public build")
    env = os.environ.copy()
    env["PLATFORMIO_BUILD_DIR"] = str(work / "build")
    env["PATH"] = str(Path(sys.executable).parent) + os.pathsep + env["PATH"]
    env["PYTHONUTF8"] = "1"
    env.pop("PYTHONPATH", None)
    subprocess.run([sys.executable, "-m", "platformio", "run", "-e", "gongga",
                    "-j", str(jobs)], cwd=source, env=env, check=True)
    result = work / "build" / "gongga"
    files = {name: (result / name).read_bytes() for name in
             ("bootloader.bin", "partitions.bin", "firmware.bin")}
    if sha256(files["partitions.bin"]).hexdigest() != PARTITION_SHA:
        raise ValueError("Partition layout changed. Check board/partitions.csv.")
    check_image(files["bootloader.bin"], 0x8000, "bootloader")
    check_image(files["firmware.bin"], APP_BYTES, "firmware")
    app = files["firmware.bin"]
    if b"SnowFrame Meili 0.58-public" not in app or b"GGIC" in app or b"NAMR57" in app:
        raise ValueError("Unexpected build or migration command")
    if (source / "main" / "MEILI30.BIN").read_bytes() not in app:
        raise ValueError("Built-in Meili payload missing")
    for scene, data in packs:
        if data in app or sha256(data).digest() not in app:
            raise ValueError(f"Check external placement or scene hash for {scene}")
    output = ROOT / "dist" / "payload"
    output.mkdir(parents=True, exist_ok=True)
    for name, data in files.items():
        (output / name).write_bytes(data)
        print(f"{sha256(data).hexdigest()}  {name} ({len(data)} bytes)")
    print(f"App space left: {APP_BYTES - len(files['firmware.bin'])} bytes")
    print(f"Output: {output}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--work-root", type=Path,
                        help="Parent for temporary build files (short, ASCII, no spaces)")
    parser.add_argument("-j", "--jobs", type=int, default=6)
    args = parser.parse_args()
    if args.jobs <= 0:
        parser.error("--jobs must be positive")
    if args.work_root:
        args.work_root = args.work_root.resolve()
        args.work_root.mkdir(parents=True, exist_ok=True)
        if args.work_root.is_relative_to(ROOT / "board"):
            parser.error("--work-root must be outside board/")
    with tempfile.TemporaryDirectory(prefix="sf-", dir=args.work_root) as tmp:
        work = Path(tmp).resolve()
        if not str(work).isascii() or " " in str(work) or work.is_relative_to(ROOT / "board"):
            parser.error("Specify --work-root outside board/ using short ASCII paths without spaces")
        build(work, args.jobs)


if __name__ == "__main__":
    main()
