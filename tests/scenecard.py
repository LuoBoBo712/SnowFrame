"""Run V0.58's production gallery, TF worker and renderer against public assets.

Requires Zig C++ and Python 3. No ESP-IDF, connected board or actual TF card
is needed. The test uses temporary pack copies and in-memory file faults.
"""
from hashlib import sha256
from pathlib import Path
import os
import re
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
main = root / "board/main"
snow = root / "board/components/snow"
assets = [
    ("GRCLOSE.BIN", "GGCLOSE.BIN", "close"),
    ("GRWIDE.BIN", "GGINSTALL.BIN", "wide"),
    ("MEILI30.BIN", "MEILI30.BIN", "meili"),
]

with tempfile.TemporaryDirectory(prefix="snowframe-card-") as folder:
    tmp = Path(folder)
    for name in ("esp_attr.h", "esp_log.h", "esp_timer.h", "esp_err.h", "esp_heap_caps.h", "mbedtls/sha256.h"):
        path = tmp / name
        path.parent.mkdir(exist_ok=True)
        path.write_text("// See tests/scenecard.cpp\n", encoding="ascii")

    # Verify each public pack against the firmware's own copy and header.
    # The mock stream compares all bytes in order and uses these digests.
    rows = []
    for name, source, tag in assets:
        data = (root / ("" if tag == "meili" else "scenes") / name).read_bytes()
        digest = sha256(data).digest()
        header = (main / f"{tag}_meta.h").read_text(encoding="ascii")
        size = re.search(rf"{tag}Size\s*=\s*(\d+)", header)
        expected = re.search(rf"{tag}SHA\[32\]\s*=\s*\{{([^}}]+)\}}", header)
        if (data != (main / source).read_bytes()
                or not size or len(data) != int(size[1])
                or not expected or bytes(map(int, expected[1].split(","))) != digest):
            raise ValueError(f"{name} disagrees with {source} or {tag}_meta.h")
        (tmp / name).write_bytes(data)
        if tag != "meili":
            rows.append('{"' + name + '",' + str(len(data)) + ',{' + ','.join(map(str, digest)) + '}},')
    (tmp / "fixtures.h").write_text("\n".join(rows), encoding="ascii")

    exe = tmp / ("card.exe" if os.name == "nt" else "card")
    subprocess.run([
        os.environ.get("ZIG", "zig"), "c++", "-std=c++17", "-O2", "-UNDEBUG",
        "-I", tmp, "-I", main, "-I", snow, root / "tests/scenecard.cpp", "-o", exe,
    ], cwd=tmp, env=dict(os.environ, ZIG_LOCAL_CACHE_DIR=str(tmp / "cache")), check=True)
    subprocess.run([exe], cwd=tmp, check=True, timeout=45)
