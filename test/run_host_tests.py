"""Compile portable firmware tests on Windows/MSVC or Linux/macOS C++."""
import os
from pathlib import Path
import shutil
import subprocess
import sys
from callback_fixture import write_fixture

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / ".pio" / "host-tests"
OUT.mkdir(parents=True, exist_ok=True)
env = os.environ.copy()
compiler = shutil.which("g++") or shutil.which("clang++") or shutil.which("cl")
msvc = bool(compiler and Path(compiler).stem.lower() == "cl")

if not compiler and os.name == "nt":
    base = Path(os.environ.get("ProgramFiles(x86)", r"C:\Program Files (x86)"))
    vswhere = base / "Microsoft Visual Studio" / "Installer" / "vswhere.exe"
    if vswhere.exists():
        install = subprocess.check_output([
            str(vswhere), "-latest", "-products", "*", "-requires",
            "Microsoft.VisualStudio.Component.VC.Tools.x86.x64", "-property", "installationPath"
        ], text=True).strip()
        if install:
            def version(path):
                return tuple(int(n) for n in path.name.split("."))
            vc = max((Path(install) / "VC/Tools/MSVC").iterdir(), key=version)
            kits = base / "Windows Kits/10"
            sdk = max((kits / "Include").iterdir(), key=version)
            tool_bin = vc / "bin/Hostx64/x64"
            compiler = str(tool_bin / "cl.exe")
            env["PATH"] = str(tool_bin) + os.pathsep + env["PATH"]
            env["INCLUDE"] = os.pathsep.join(str(p) for p in [
                vc / "include", sdk / "ucrt", sdk / "shared", sdk / "um"])
            lib = kits / "Lib" / sdk.name
            env["LIB"] = os.pathsep.join(str(p) for p in [
                vc / "lib/x64", lib / "ucrt/x64", lib / "um/x64"])
            msvc = True

if not compiler:
    sys.exit("Need MSVC C++ Build Tools, g++, or clang++ for host tests.")

callback_source = write_fixture(ROOT, OUT)
tests = ["curtain_position_test", "curtain_motion_test", "demo_motion_test", "mqtt_callback_test", "mqtt_callback_demo_test"]
for name in tests:
    source = callback_source if name.startswith("mqtt_callback_") else ROOT / "test" / (name + ".cpp")
    exe = OUT / (name + (".exe" if os.name == "nt" else ""))
    if msvc:
        args = [compiler, "/nologo", "/std:c++17", "/W4", "/EHsc", "/UNDEBUG", "/I" + str(ROOT / "include"),
                str(source), "/Fe:" + str(exe), "/Fo:" + str(OUT / (name + ".obj")),
                "/link", "/INCREMENTAL:NO"]
    else:
        args = [compiler, "-std=c++17", "-Wall", "-Wextra", "-pedantic", "-UNDEBUG", "-I" + str(ROOT / "include"),
                str(source), "-o", str(exe)]
    if name == "mqtt_callback_demo_test":
        args.insert(1, "/DTEST_DEMO_AUTO_LIMITS=1" if msvc else "-DTEST_DEMO_AUTO_LIMITS=1")
    subprocess.run(args, cwd=OUT, env=env, check=True)
    subprocess.run([str(exe)], cwd=ROOT, env=env, check=True)
subprocess.run(["node", str(ROOT / "test/sv1_contract.js")], cwd=ROOT, check=True)
print("PASS: host firmware/model/callback tests and wiring/group-flow structure; not an E2E demo")
