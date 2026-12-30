"""Package only the verified public TF contents, independently of the local build."""
from hashlib import sha256
from zipfile import ZipFile, ZipInfo, ZIP_DEFLATED

from build_firmware import ROOT, check_assets, external_packs


def main():
    board = ROOT / "board/main"
    check_assets(board)
    files = dict(external_packs(board))
    if len(files) != 30:
        raise ValueError("Expected 30 TF packs")
    files["README.md"] = (ROOT / "scenes/README.md").read_bytes()
    files["worlds.json"] = (ROOT / "scenes/worlds.json").read_bytes()
    files["THIRD_PARTY.md"] = (ROOT / "THIRD_PARTY.md").read_bytes()
    files["LICENSE"] = (ROOT / "LICENSE").read_bytes()
    files["SHA256SUMS.txt"] = "".join(
        f"{sha256(data).hexdigest()}  {name}\n" for name, data in files.items()
    ).encode("ascii")
    name = ROOT / "dist/SnowFrame-0.58-TF.zip"
    name.parent.mkdir(exist_ok=True)
    with ZipFile(name, "w") as z:
        for filename, data in files.items():
            z.writestr(ZipInfo(filename), data, compress_type=ZIP_DEFLATED)
    with ZipFile(name) as z:
        if set(z.namelist()) != set(files) or any(z.read(n) != data for n, data in files.items()):
            raise ValueError("TF archive verification failed")
    print(f"Verified {name.name}: 30 scenes, {name.stat().st_size} bytes")


if __name__ == "__main__":
    main()
