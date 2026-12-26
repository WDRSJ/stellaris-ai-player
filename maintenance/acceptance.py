"""Join observed suite IDs, test the built distribution and emit a portable report."""
from datetime import datetime, timezone
from hashlib import sha256
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
from zipfile import ZipFile, ZIP_DEFLATED
from installer_matrix import run_matrix
from session_receipts import summarize

ROOT = Path(__file__).resolve().parents[1]


def check(ok, msg):
    if not ok:
        raise ValueError(msg)


def read(path):
    return json.loads(path.read_text("utf8"))


def digest(path):
    return sha256(path.read_bytes()).hexdigest()


def provenance():
    commit = None
    if (ROOT / ".git").exists():
        def git(*args):
            return subprocess.check_output(["git", *args], cwd=ROOT, text=True).strip()
        if not git("status", "--porcelain", "--untracked-files=normal"):
            commit = git("rev-parse", "HEAD")
    return dict(commit=commit, run=os.getenv("GITHUB_RUN_ID"),
                timestamp=datetime.now(timezone.utc).isoformat(),
                dependency_lock_sha256=digest(ROOT/"mcp-server/package-lock.json"))


def rebuild_export(archive, node_root, build):
    # Only invoked on our own just-generated Source.zip. No repository,
    # parent node_modules, precompiled plugin or installed game is required.
    env = {k: v for k, v in os.environ.items()
           if k.upper() not in {"NODE_PATH", "NODE_OPTIONS", "GIT_DIR", "GIT_WORK_TREE", "PYTHONPATH"}}
    with tempfile.TemporaryDirectory(prefix="sap18-") as temp, ZipFile(archive) as original:
        root = Path(temp).resolve()
        check(not root.is_relative_to(ROOT), "Use a temporary directory outside the repository")
        original.extractall(root)
        check(not any((root / p).exists() for p in (".git", "build", "mcp-server/node_modules", "mcp-server/dist")),
              "Expected a source-only build")
        subprocess.run(["pwsh", "-NoProfile", "-File", "./maintain.ps1", "Check", "-KeepBuild"],
                       cwd=root, env=env, check=True, timeout=3600)
        summary = read(root / "build/regression.json")
        check(summary["build"] == build, "Export regression identity")
        result = subprocess.run([sys.executable, "-B", "m56/unified/build.py", "--node-root", node_root.resolve()],
                                cwd=root, env=env, check=True, stdout=subprocess.PIPE, encoding="utf8", timeout=600)
        folder = Path(result.stdout.splitlines()[0]).resolve(strict=True)
        check(folder.is_relative_to(root) and len(list(folder.glob("*-Setup.exe"))) == 1 and
              len(list(folder.glob("*-Launcher.zip"))) == 1, "Missing clean build artifacts")
        with ZipFile(folder / "source.zip") as second:
            check(original.namelist() == second.namelist() and
                  all(original.read(name) == second.read(name) for name in original.namelist()),
                  "Clean rebuild changed the export")
        return dict(build=build, source_sha256=digest(archive), files=len(original.namelist()),
                    node=sum(row["tests"] for row in summary["node"].values()),
                    native=len(summary["native"]["ids"]), exchange=summary["exchange"]["tests"],
                    source_roundtrip=True)


def check_cases(plan, regression, product, matrix):
    runs = matrix["runs"]
    for index, run in enumerate(runs):
        stages = [s["stage"] for s in run["steps"]]
        check(stages == [("previous" if index else "fresh"), "upgrade", "restore", "reupgrade"], stages)
        check(run["current"]["build"] == product["build"] and run["runP0_import_verified"]
              and run["host_profile"] == "isolated_bundle_verified"
              and run["peer_without_dsh"] == "validated_to_owner_check", "role validation missing")
    check(runs and runs[0]["seed"] == "Setup", "fresh Setup was not run")
    installed = {r["origin"]["version"] for r in runs[1:]}
    native = set(regression["native"]["ids"])
    negative = set(product["negative"])
    if "P1_desync" in native:
        negative.add("peer")
    if matrix["source"]["detected_omission"] and runs[0]["current"]["detected_omission"]:
        negative.add("missing_module")
    completed = dict(native=native, package=set(product["tests"]), node=set(regression["node"]),
                     installer={"fresh","roles","restore"}, negative=negative, release={"contents"},
                     exchange={"exchange"} if regression["exchange"]["tests"] else set(),
                     local={"upgrade_"+v.replace(".","") for v in installed}, remote=set(), excluded=set())
    if product.get("session_receipts"):
        completed["local"].add("single")
    if matrix.get("rebuild", {}).get("source_roundtrip"):
        completed["local"].add("export_build")
    observations = {}
    for case in plan["cases"]:
        name, runner = case["id"], case["runner"]
        check(name not in observations and (ROOT/case["entry"]).is_file(), name)
        check(runner in plan["commands"] and case["tests"], name)
        missing = set(case["tests"]) - completed[runner]
        check(not missing or runner in {"excluded","remote","local"}, f"{name}: missing {missing}")
        status = "passed" if not missing else "not_applicable" if runner == "excluded" else "not_run"
        observations[name] = {**case, "status": status, "not_run": sorted(missing)}
    for runner in ("node","native","package","negative","installer","exchange","release"):
        required = [t for c in plan["cases"] if c["runner"] == runner for t in c["tests"]]
        check(required and set(required) == completed[runner], f"unmapped {runner} coverage")
    return observations


def verify(folder, src, v, prefix, args):
    key = "Stellaris-AI-Player-v"+v["version"]
    skill = ROOT/"docs/stellaris-ai-player/SKILL.md"
    with ZipFile(folder/(key+"-DSH-Skill.zip"), "x", ZIP_DEFLATED) as bundle:
        bundle.write(skill, "stellaris-ai-player/SKILL.md")
    with ZipFile(folder/(key+"-DSH-Skill.zip")) as bundle:
        check(bundle.read("stellaris-ai-player/SKILL.md") == skill.read_bytes(), "skill")
    required = {key+"-Guide-zh-CN.pdf", key+"-Guide-EN.pdf", key+"-DSH-Skill.zip",
                "MCP-Quickstart.md","MCP-Quickstart-EN.md","release.json","notes.md",
                *(prefix+"-"+suffix for suffix in ("Launcher.zip","Setup.exe","Source.zip"))}
    check(required == {p.name for p in folder.iterdir() if p.is_file() and p.stat().st_size}, "release inventory")
    regression = read(ROOT/"build/regression.json")
    check(regression["build"] == v["build"], "regression build mismatch")
    subprocess.run(["node", ROOT/"maintenance/product.mjs", src/"unpacked/stellaris-ai-player", src],
                   cwd=ROOT, check=True, timeout=360)
    product = read(src/"packaged.json")
    if args.session_trace or args.live_session:
        check(args.session_trace and args.live_session, "Supply both trace and session")
        product["session_receipts"] = summarize(args.session_trace, args.live_session, product["build"])
    rebuild = (rebuild_export(folder/(prefix+"-Source.zip"), args.node_root, product["build"])
               if args.verify_source else None)
    matrix = run_matrix(folder/(prefix+"-Launcher.zip"), folder/(prefix+"-Setup.exe"), folder/(prefix+"-Source.zip"),
                        previous=args.upgrade_from, launcher_dir=args.launcher_dir)
    check(matrix["build"] == product["build"] == v["build"], "package mismatch")
    if rebuild:
        check(rebuild["source_sha256"] == matrix["source"]["sha256"], "Rebuilt and installed sources differ")
        matrix["rebuild"] = rebuild
    plan = read(ROOT/"maintenance/acceptance.json")
    cases = check_cases(plan, regression, product, matrix)
    report = dict(**v, provenance=provenance(), commands=plan["commands"], cases=cases, regression=regression,
                  packaged=product, installation=matrix,
                  scope=["Production MCP over stdio with deterministic game responses.",
                         "Two protocol instances on one machine with transport and game fixtures.",
                         "No model, real Steam network, game lockstep or OOS claim from these tests.",
                         "按维护者决定，本版未进行双机实机验收。"])
    payload = json.dumps(report, indent=2, ensure_ascii=False)
    check(str(Path.home()).replace("\\","/").casefold() not in payload.replace("\\\\","/").casefold(), "local path")
    (folder/(key+"-Acceptance.json")).write_text(payload+"\n", encoding="utf8")
    # GitHub's generated source archives and this file itself are not published inputs.
    lines = [digest(p)+"  "+p.name for p in sorted(folder.iterdir()) if p.name not in {"release.json","notes.md"}]
    (folder/"SHA256SUMS.txt").write_text("\n".join(lines)+"\n", encoding="ascii", newline="\n")
