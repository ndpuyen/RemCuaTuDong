"""Package source + current flow exports + Wokwi binaries. No deployment."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import zipfile

ROOT = Path(__file__).resolve().parents[1]
FLOW_JSON = {
    "MainFlow_SmartCurtain_SV2_Completed.json", "Voice_SmartCurtain.json",
    "Telegram_SmartCurtain.json", "RemCuaTuDong.json", "package.json", "package-lock.json",
}
ROOT_FILES = {"platformio.ini", "diagram.json", "wokwi.toml", ".gitignore", "Start-RemCuaTuDong.cmd"}


def include(path):
    rel = path.relative_to(ROOT)
    if any(p in {"__pycache__", "node_modules", ".node-red-remcua"} for p in rel.parts):
        return False
    if path.suffix.lower() in {".md", ".pyc", ".obj", ".exe"}:
        return False
    if len(rel.parts) == 1:
        return rel.name in ROOT_FILES
    if rel.parts[0] == "nodered":
        return path.suffix.lower() in {".js", ".cjs"} or rel.name in FLOW_JSON
    if rel.parts[0] in {"src", "include", "test", "tools"}:
        return path.suffix.lower() in {".cpp", ".h", ".js", ".cjs", ".py", ".ps1", ".json"}
    return rel.as_posix() in {".pio/build/esp32dev/firmware.bin", ".pio/build/esp32dev/firmware.elf"}


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--output", type=Path, default=ROOT.parent / "RemCuaTuDong.zip")
    args = parser.parse_args()
    output = args.output.resolve()
    candidates = [ROOT / name for name in ROOT_FILES]
    for directory in ["src", "include", "nodered", "test", "tools"]:
        candidates.extend((ROOT / directory).rglob("*"))
    candidates.extend(ROOT / ".pio/build/esp32dev" / name for name in ["firmware.bin", "firmware.elf"])
    files = sorted({p for p in candidates if p.is_file() and include(p)})
    assert (ROOT / "nodered/RemCuaTuDong.json") in files
    assert (ROOT / ".pio/build/esp32dev/firmware.bin") in files
    assert (ROOT / ".pio/build/esp32dev/firmware.elf") in files
    entries = {p.relative_to(ROOT).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest() for p in files}
    output.parent.mkdir(parents=True, exist_ok=True)
    temporary = output.with_suffix(".zip.tmp")
    with zipfile.ZipFile(temporary, "w", compression=zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for p in files:
            z.write(p, "RemCuaTuDong/" + p.relative_to(ROOT).as_posix())
        z.writestr("RemCuaTuDong/PACKAGE_SHA256.json", json.dumps(entries, indent=2) + "\n")
    with zipfile.ZipFile(temporary) as z:
        assert z.testzip() is None
        for rel, digest in entries.items():
            assert hashlib.sha256(z.read("RemCuaTuDong/" + rel)).hexdigest() == digest
    os.replace(temporary, output)
    print(f"Verified {len(files)} files + checksum manifest, CRC and SHA256. ZIP: {output}")
    print(f"Size: {output.stat().st_size / 1024 / 1024:.2f} MiB; one RemCuaTuDong root.")


if __name__ == "__main__":
    main()
