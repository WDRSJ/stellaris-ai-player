"""Run shipped offline tests after compiling the MCP server. No installed game is required."""
from pathlib import Path
import json
import os
import shutil
import subprocess
import tempfile


HERE = Path(__file__).resolve().parent
ROOT = HERE.parent


def run(*args, **opts):
    subprocess.run(args, cwd=ROOT, check=True, **opts)


def main():
    node = shutil.which("node")
    if not node or not (ROOT / "mcp-server/dist/index.js").is_file():
        raise SystemExit("Install Node and build mcp-server before running regression.py")
    cases = json.loads((HERE / "tests.json").read_text(encoding="utf-8"))
    for name in cases:
        path = (ROOT / name).resolve()
        if not path.is_relative_to(ROOT) or not path.is_file():
            raise SystemExit(f"Missing public test input: {name}")

    (ROOT / "build").mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="checks-", dir=ROOT / "build") as folder:
        # Both node:os.tmpdir() and the solo continuity fixtures stay isolated.
        env = dict(os.environ, TEMP=folder, TMP=folder, TMPDIR=folder)
        for name in cases:
            if name.endswith(".mjs"):
                print(f"Running {name}", flush=True)
                run(node, name, folder, env=env, timeout=180)

        cmake = shutil.which(os.environ.get("CMAKE_EXE") or "cmake")
        if not cmake:
            raise SystemExit("Set CMAKE_EXE to the x64 Visual Studio CMake executable")
        native = Path(folder) / "native"
        run(cmake, "-S", HERE / "native", "-B", native, "-G", "Visual Studio 17 2022", "-A", "x64")
        run(cmake, "--build", native, "--config", "Release", "--parallel", "2", "--", "/nr:false")
        run(Path(cmake).with_name("ctest.exe"), "--test-dir", native, "-C", "Release", "--output-on-failure")


if __name__ == "__main__":
    main()
