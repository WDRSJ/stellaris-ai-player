"""Build a fresh release directory. Publishing is reserved to the Actions draft job."""
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import version
import guides

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "m56/unified"))
import build
import acceptance


def notes(v, title):
    change = json.loads((ROOT / "maintenance/changes.json").read_text("utf8"))
    if not all(isinstance(p, list) and len(p) == 2 and all(isinstance(s,str) and s.strip() for s in p)
               for p in change["changes"]):
        raise ValueError("changes.json requires Chinese and English pairs")
    lines = [f"# {title}", "", v["build"], ""]
    docs = f"https://github.com/WDRSJ/stellaris-ai-player/releases/download/v{v['version']}/"
    if os.environ.get("GITHUB_ACTIONS") != "true":
        docs = ""
    manual = f"{docs}Stellaris-AI-Player-v{v['version']}-Guide-"
    lines.extend([f"[中文玩家手册]({manual}zh-CN.pdf) · [MCP 快速接入]({docs}MCP-Quickstart.md)",
                  f"[English player guide]({manual}EN.pdf) · [MCP setup]({docs}MCP-Quickstart-EN.md)", ""])
    # GitHub-generated comparisons are linked rather than copying unchecked
    # commit bodies or private local history into the release.
    prior = subprocess.run(["git", "tag", "--list", "v*"], cwd=ROOT, text=True,
                           stdout=subprocess.PIPE, stderr=subprocess.DEVNULL) if (ROOT / ".git").exists() and shutil.which("git") else None
    import re
    def parts(tag):
        return tuple(map(int,tag.split(".")))
    previous = max((t[1:] for t in (prior.stdout.splitlines() if prior else [])
                    if re.fullmatch(r"v\d+\.\d+\.\d+",t) and parts(t[1:]) < parts(v["version"])),
                   key=parts, default=None)
    base = change["base"]
    if not re.fullmatch(r"\d+\.\d+\.\d+",base):
        raise ValueError("Expected previous release number")
    # A local or shallow clone may be missing the latest published tag.
    current_notes = change.get("target") == v["version"]
    if (previous is None or (current_notes and parts(previous) < parts(base))) and parts(base) < parts(v["version"]):
        previous = base
    changes = list(change["changes"]) if previous == base and ("target" not in change or current_notes) else []
    # A later release without curated notes still gets a bilingual summary of
    # the changed components, without publishing commit messages or local paths.
    if previous and prior and not changes:
        result = subprocess.run(["git", "diff", "--name-only", "v"+previous, "HEAD"],
                                cwd=ROOT, capture_output=True, encoding="utf8")
        if result.returncode == 0:
            paths = result.stdout.splitlines()
            for roots, zh, en in (
                (("bridge/", "m51/"), "更新游戏接口和原生桥接层。", "Updated the game integration and native bridge."),
                (("mcp-server/src/", "mcp-server/P0.mjs"), "更新 DSH 玩家接口。", "Updated player tools for DSH."),
                (("m56/exchange/", "m56/current/"), "更新联机传输或诊断。", "Updated multiplayer transport or diagnostics."),
                (("m56/unified/", "plugin/"), "更新插件部署或启动器集成。", "Updated deployment or launcher integration."),
                (("maintenance/", ".github/", "scripts/", "maintain.ps1", "mcp-server/test/"),
                 "更新维护工具或回归检查。", "Updated maintenance tooling or regression coverage."),
            ):
                if any(path.startswith(roots) for path in paths):
                    changes.append([zh, en])
    for i, (heading, text, limits) in enumerate([
        ("中文", "Windows x64。安装 Setup 或从社区启动器导入 Launcher 压缩包，二选一。联机双方使用同一版。请保留旧安装包和存档副本。",
         "自动检查包括编译、离线回归和 MCP 发现。游戏内经营、多人同步及失步观察须另行验证。"),
        ("English", "Windows x64. Use Setup or import the Launcher archive with the community launcher. Use the same version on both peers. Keep a previous package and a save copy.",
         "Automation covers compilation, offline regression and MCP discovery. Live gameplay, multiplayer synchronization and desync checks require separate verification.")]):
        lines.extend(["## "+heading, "", text, ""])
        lines.extend("- "+pair[i] for pair in changes)
        lines.extend(["",limits,""])
    if previous and os.environ.get("GITHUB_ACTIONS") == "true":
        lines.append(f"[变更对比 / Compare changes](https://github.com/WDRSJ/stellaris-ai-player/compare/v{previous}...v{v['version']})")
    return "\n".join(lines)+"\n"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--node-root",type=Path,required=True)
    parser.add_argument("--isolated",action="store_true")
    parser.add_argument("--verify-source",action="store_true")
    parser.add_argument("--session-trace",type=Path)
    parser.add_argument("--live-session")
    parser.add_argument("--previous",type=Path)
    parser.add_argument("--upgrade-from",type=Path,action="append",default=[])
    parser.add_argument("--launcher-dir",type=Path)
    args = parser.parse_args()
    v = version.check()
    prefix = version.asset_prefix(v)
    title = ("Stellaris AI Player 1.8.0 Final" if v["version"] == "1.8.0" else
             f"Stellaris AI Player v{v['version']} | Stellaris {v['game']}")
    dest = ROOT / "artifacts" / prefix
    if dest.resolve() != dest:
        raise ValueError("Redirected artifacts directory")
    cmd = [sys.executable,"-B","m56/unified/build.py","--node-root",args.node_root]
    if args.isolated or args.previous:
        cmd.append("--validate-isolated")
    if args.previous:
        cmd.extend(["--previous",args.previous.resolve(strict=True)])
    run = subprocess.run(cmd, cwd=ROOT, stdout=subprocess.PIPE, env=dict(os.environ,PYTHONUTF8="1"),
                         encoding="utf8",check=True)
    src = Path(run.stdout.splitlines()[0]).resolve(strict=True)
    assert src.parent == ROOT / "build" / v["build"].removeprefix("M5.6-") / "deploy"
    dest.parent.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=dest.parent) as temp:
        folder = Path(temp)
        for ext in ("Setup.exe", "Launcher.zip","Source.zip"):
            name = prefix + "-" + ext
            original = src / ("source.zip" if ext=="Source.zip" else name)
            shutil.copyfile(original, folder/name)
            if original.read_bytes() != (folder/name).read_bytes():
                raise ValueError(name)
        guides.export(folder,v["version"])
        (folder/"notes.md").write_text(notes(v,title),encoding="utf8")
        (folder/"release.json").write_text(json.dumps(dict(**v,tag="v"+v["version"],title=title,prefix=prefix),indent=2)+"\n",encoding="utf8")
        acceptance.verify(folder, src, v, prefix, args)
        dest.mkdir(exist_ok=True)
        for p in folder.iterdir():
            p.replace(dest / p.name)
    print(title, dest, sep="\n")


if __name__ == "__main__":
    main()
