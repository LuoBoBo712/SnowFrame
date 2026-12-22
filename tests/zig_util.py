import os,shutil
def zig_binary():
    return os.environ.get("ZIG") or shutil.which("zig") or "zig"
