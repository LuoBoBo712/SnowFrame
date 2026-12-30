# SPDX-License-Identifier: GPL-3.0-only
"""Build a self-contained, offline Windows installer from dist/payload."""
from pathlib import Path
from importlib import metadata
import os
import hashlib
import json
import sys
import subprocess
import engine

root = Path(__file__).resolve().parents[1]
os.chdir(root)
payload = root / "dist/payload"
source = root / "scenes"
hashes = {name: hashlib.sha256((payload/name).read_bytes()).hexdigest() for name in engine.FILES.values()}
hashes.update({name: hashlib.sha256((source/name).read_bytes()).hexdigest() for name in engine.SCENES})
(payload/"sha256.json").write_text(json.dumps(hashes, indent=2), "utf8")
engine.images(payload)
engine.scenes(payload, source)
notices = [f"SnowFrame {engine.VERSION}   /   GPL-3.0-only installer   /   MIT original firmware",
           f"Corresponding source: https://github.com/LuoBoBo712/SnowFrame/tree/v{engine.VERSION}"]
for path in ("THIRD_PARTY.md","LICENSE","installer/LICENSE","board/components/snow/OFL.txt",
             "board/main/dr_libs/LICENSE","board/main/audio_LICENSE.txt","board/main/esp_codec/LICENSE"):
    notices += [path,Path(path).read_text("utf8")]
base = Path(sys.base_prefix)
for f in (base/"LICENSE.txt",base/"tcl/tcl8.6/license.terms",base/"tcl/tk8.6/license.terms"):
    if f.is_file():
        notices.append(f.read_text("utf8", errors="replace"))
for line in Path("installer/requirements.txt").read_text("ascii").splitlines():
    dist = metadata.distribution(line.split("==")[0])
    notices.append(line)
    for file in dist.files or []:
        if ".dist-info/" in str(file) and file.name.lower().startswith(("licen","copying","notice")):
            notices.append(dist.locate_file(file).read_text("utf8",errors="replace"))
(payload/"notices.txt").write_text("\n\n".join(notices),"utf8")
name = f"SnowFrame-{engine.VERSION}-Windows-x64"
subprocess.run([sys.executable,"-m","PyInstaller","--noconfirm","--clean","--onefile","--windowed",
                "--noupx","--name",name,"--workpath","build","--specpath",".",
                "--icon","docs/predawn-red.png","--collect-all","esptool",
                "--add-data","docs/predawn-red.png:docs",
                *[arg for f in engine.SCENES for arg in ("--add-data", "scenes/"+f+":scenes")],
                *[arg for f in (*engine.FILES.values(),"sha256.json","notices.txt")
                  for arg in ("--add-data","dist/payload/"+f+":payload")],
                "installer/app.py"],check=True)
out = root/"dist"/(name+".exe")
subprocess.run([out,"--self-test"],check=True,timeout=100)
print("Self-test OK",out,hashlib.sha256(out.read_bytes()).hexdigest())
