"""Native rendering vs. 310 independent reference images (little-endian RGB565)."""
from pathlib import Path
from hashlib import sha256
import json
import os
import subprocess
import tempfile
from zig_util import zig_binary

here = Path(__file__).resolve().parent
frames = json.loads((here / "frames58.json").read_text(encoding="utf8"))
jobs, expected = [], {}
for i, name in enumerate(["GRCLOSE", "GRWIDE", "MEILI30", None] + [f"W{k:02d}" for k in range(4, 32)]):
    if not name:
        continue
    shots = frames[name + ".BIN"]
    jobs.append(str(len(shots)))
    for j, (mark, day, second, digest) in enumerate(shots):
        jobs.append(f"{day} {second} {int(mark == 'right') - int(mark == 'left')}")
        expected[f"{i:02d}-{j:02d}.raw"] = (name, mark, digest)

with tempfile.TemporaryDirectory(prefix="snow-frames-") as d:
    exe = Path(d) / ("frames.exe" if os.name == "nt" else "frames")
    subprocess.run([zig_binary(), "c++", "-std=c++17", "-O3", "-UNDEBUG", "-ffp-contract=off",
                    "-I", here.parent / "board/components/snow", here / "frames58.cpp", "-o", exe], check=True)
    subprocess.run([exe, d], cwd=here.parent, input="\n".join(jobs) + "\n", text=True, check=True)
    for filename, (name, mark, digest) in expected.items():
        raw = (Path(d) / filename).read_bytes()
        if len(raw) != 480 * 480 * 2 or sha256(raw).hexdigest() != digest:
            raise ValueError(f"Rendering changed at {name} / {mark}")
print(f"PASS {len(expected)} exact 480 x 480 reference frames")
