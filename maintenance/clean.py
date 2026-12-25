"""Remove only generated trees in this checkout. Never follow a junction."""
import argparse
import re
import shutil
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def clean(deps=False, artifacts=False, preview=False):
    if not (ROOT / "plugin/stl-plugin.template.json").is_file() or not (ROOT / "version.json").is_file():
        raise RuntimeError("Not a Stellaris AI Player source directory")
    paths = ["mcp-server/dist", "maintenance/__pycache__", "m56/unified/__pycache__"]
    if deps:
        paths.append("mcp-server/node_modules")
    build = ROOT / "build"
    if build.exists():
        if build.resolve() != build:
            raise RuntimeError("Redirected build directory")
        for child in build.iterdir():
            if re.fullmatch(r"p0-\d{8}\.\d+", child.name):
                paths.extend(f"build/{child.name}/{p}" for p in
                             ("x64", "exchange", "deploy", "ts.log", "configure.log", "msvc.log"))
            elif re.fullmatch(r"checks-[a-z0-9_-]+|tooling", child.name):
                paths.append("build/" + child.name)
    if artifacts:
        folder = ROOT / "artifacts"
        if folder.exists() and folder.resolve() == folder:
            for child in folder.iterdir():
                if re.fullmatch(r"Stellaris-AI-Player-v\d+\.\d+\.\d+-Stellaris-\d+\.\d+\.\d+", child.name):
                    for f in ("-Setup.exe","-Launcher.zip","-Source.zip"):
                        paths.append(f"artifacts/{child.name}/{child.name}{f}")
                    paths += [f"artifacts/{child.name}/{n}" for n in ("notes.md","release.json")]
    for rel in paths:
        p = ROOT / rel
        if p.is_symlink() or p.is_junction() or p.resolve() != p or not p.is_relative_to(ROOT):
            raise RuntimeError(f"Refusing redirected path {rel}")
        if p.exists():
            print("Would remove" if preview else "Removing", rel)
            if not preview:
                if p.is_dir():
                    shutil.rmtree(p)
                else:
                    p.unlink()
        if not preview and p.parent != ROOT and p.parent.exists() and not any(p.parent.iterdir()):
            p.parent.rmdir()


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("--deps", action="store_true")
    cli.add_argument("--artifacts", action="store_true", help="Also delete generated deliverables")
    cli.add_argument("--preview", action="store_true")
    args = cli.parse_args()
    clean(args.deps, args.artifacts, args.preview)
