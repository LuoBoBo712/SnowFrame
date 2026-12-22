"""Exercise the music order state machine with simulated indices only."""
import os
from pathlib import Path
import subprocess as sp
import tempfile

here = Path(__file__).resolve().parent
main = here.parents[1] / "board/main"
with tempfile.TemporaryDirectory(prefix="sf-order51-") as folder:
    tmp = Path(folder)
    exe = tmp / ("check.exe" if os.name == "nt" else "check")
    sp.run([os.environ.get("ZIG", "zig"), "c++", "-std=c++17", "-O2", "-UNDEBUG",
            "-Wall", "-Wextra", "-Werror", "-I", main, here / "check.cpp", "-o", exe],
           cwd=tmp, env=dict(os.environ, ZIG_LOCAL_CACHE_DIR=str(tmp / "cache")), check=True)
    report = sp.check_output([exe], cwd=tmp, text=True, timeout=20)
    print(report, end="")
    (here / "results.txt").write_text(report, "utf8")
