"""Execute the shipped Node, MSVC Release and Exchange suites without a game."""
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile

from native_checks import run_native


HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
BUILD = ROOT / "build"
REPORT = BUILD / "regression"


def require(ok, message):
    if not ok:
        raise RuntimeError(message)


def read(path):
    return json.loads(path.read_text(encoding="utf-8-sig"))


def discover():
    cases = read(HERE / "tests.json")
    require(isinstance(cases, list) and cases and all(isinstance(x, str) for x in cases),
            "Invalid or empty public test manifest")
    expected = {"maintenance/native/CMakeLists.txt"}
    for folder, pattern in (("mcp-server/test", "*"), ("scripts", "test*"), ("m56/exchange", "Test*")):
        for path in (ROOT / folder).rglob(pattern):
            if path.is_file() and path.suffix.lower() in {".mjs", ".cjs", ".js", ".ts", ".cpp", ".cs", ".py", ".cc", ".cxx", ".ps1"}:
                expected.add(path.relative_to(ROOT).as_posix())
    require(len(cases) == len(set(cases)), "Duplicate test manifest entry")
    require(expected == set(cases), f"Unregistered or missing tests: {sorted(expected ^ set(cases))}")
    for name in cases:
        path = ROOT / name
        require(path.resolve() == path and path.is_file(), f"Missing or redirected test source: {name}")
        require(name in {"maintenance/native/CMakeLists.txt", "m56/exchange/TestExchange.cs"} or
                re.fullmatch(r"(?:mcp-server/test/[\w.-]+\.mjs|scripts/test_m56_\w+\.cpp)", name),
                f"No runner registered for {name}")
    require("m56/exchange/TestExchange.cs" in cases, "Missing Exchange suite")
    modules = [ROOT / name for name in cases if name.endswith(".mjs")]
    require(modules and len({p.stem for p in modules}) == len(modules), "Missing or duplicate Node suites")
    return modules


def execute(args, folder, log, timeout, **extra):
    folder.mkdir(parents=True, exist_ok=True)
    env = dict(os.environ, TEMP=str(folder), TMP=str(folder), TMPDIR=str(folder), **extra)
    with log.open("wb") as stream:
        result = subprocess.run(args, cwd=ROOT, env=env, stdout=stream, stderr=subprocess.STDOUT, timeout=timeout)
    text = log.read_text(encoding="utf-8-sig", errors="replace")
    require(result.returncode == 0, f"{log.name} exited {result.returncode}. See {log}\n{text[-1800:]}")
    return text


def parse_tap(text, name):
    """Require a complete flat node:test TAP plan, receipts and final counters."""
    def count(key):
        matches = re.findall(rf"^# {key} (\d+)$", text, re.M)
        require(len(matches) == 1, f"{name}: missing or duplicate TAP counter {key}")
        return int(matches[0])

    n = count("tests")
    require(n and count("pass") == n and not any(count(k) for k in ("suites", "fail", "cancelled", "skipped", "todo")),
            f"{name}: empty, incomplete or skipped test suite")
    require(re.findall(r"^1\.\.(\d+)$", text, re.M) == [str(n)] and
            not re.search(r"^\s*(?:not ok|Bail out!|ok .*#\s*(?:SKIP|TODO)\b)|runOnly", text, re.M | re.I),
            f"{name}: invalid TAP plan or selective execution")
    rows = re.findall(r"^ok (\d+) - (.+)$", text, re.M)
    titles = [title for _, title in rows]
    require([int(i) for i, _ in rows] == list(range(1, n + 1)) and len(set(titles)) == n and
            titles == re.findall(r"^# Subtest: (.+)$", text, re.M), f"{name}: missing or duplicate TAP results")
    return {"tests": n, "passed": n}


def run_node(modules, scratch, build):
    node = shutil.which("node")
    require(node and (ROOT / "mcp-server/dist/index.js").is_file(), "Install Node and build mcp-server first")
    # An unexpected native request must never reach an installed game, even
    # when a test catches a connection exception. Only these test processes
    # load the guard. In-memory transports do not touch the system pipe.
    guard = scratch / "offline.cjs"
    guard.write_text(r"""
const {Socket,Server}=require("node:net");
for(const [proto,key] of [[Socket.prototype,"connect"],[Server.prototype,"listen"]]){
  const start=proto[key];
  proto[key]=function(...args){
    const dest=Array.isArray(args[0])?args[0][0]:args[0];
    const path=typeof dest==="string"?dest:dest?.path;
    if(typeof path==="string"&&path.replaceAll("/","\\").toLowerCase().endsWith("\\pipe\\"+process.env.RESERVED_PIPE)){
      process.once("exit",()=>{process.exitCode=1;});
      throw new Error("Production game pipe requested by an offline test");
    }
    return start.apply(this,args);
  };
}
""", encoding="utf-8")
    pipe = read(ROOT / "mcp-server/protocol.json")["pipe_name"].lower()
    summary = {}
    for module in modules:
        name = module.stem
        print(f"Running Node suite {name}", flush=True)
        source = module.read_text(encoding="utf-8-sig")
        require("node:test" in source and not re.search(
            r"\b(?:test|it|describe|suite|t)\s*\.\s*(?:only|skip|todo|runOnly)\b|\b(?:only|skip|todo)\s*:\s*true\b",
            source), f"{name}: tests must run without skip, todo or only")
        folder = scratch / name
        text = execute([node, "--test-reporter=tap", module, folder], folder, REPORT / f"{name}.tap", 180,
                       NODE_OPTIONS=f'--require "{guard.as_posix()}"', RESERVED_PIPE=pipe)
        summary[name] = parse_tap(text, name)
        if name == "century-180":
            trials = [json.loads(line[2:]) for line in text.splitlines() if line.startswith('# {"trial":')]
            require([t["trial"] for t in trials] == [1, 2, 3] and
                    all(t["build"] == build and t["months"] >= 1200 for t in trials),
                    "Incomplete or mismatched long-run diagnostics")
            summary[name]["trials"] = [{k: row[k] for k in (
                "trial", "runtime", "months", "quiet", "wakes", "seen", "dupes", "orders", "cycle_ms",
                "head_ms", "tail_ms", "page_bytes", "peak_rss_bytes", "peak_cursor_file_bytes")} for row in trials]
    return summary


def run_exchange(build, scratch):
    pwsh = shutil.which("pwsh")
    match = re.fullmatch(r"M5\.6-(p0-\d{8}\.\d+)", build)
    require(pwsh and match, "PowerShell 7 and a valid paired build are required")
    print("Running Exchange TLS loopback", flush=True)
    directory = BUILD / match[1] / "exchange"
    text = execute([pwsh, "-NoProfile", "-File", ROOT / "m56/exchange/build.ps1", "-P0", "-Tests"],
                   scratch / "exchange", REPORT / "exchange.log", 600)
    result = read(directory / "results.json")
    lab = Path(result["lab"]).resolve()
    labs = re.findall(r"^Lab (.+)$", text, re.M)
    require(len(labs) == 1 and Path(labs[0]).resolve() == lab and
            lab.parent == directory and lab.name.startswith("round-") and
            all((lab / role / ".isolated-exchange").is_file() for role in ("Host", "Peer")),
            "Stale or non-isolated Exchange result")
    tests = result["tests"]
    count = result["passed"]
    require(type(count) is int and count > 0 and len(tests) == count and
            re.findall(r"^PASS (.+)$", text, re.M) == [*tests, str(count)] and
            result["actual_executable"] is True and result["game"] is False and
            result["input"] == "synthetic" and result["transport"] == "TLS loopback" and
            result["restricted_path"] is True, "Incomplete or inconsistent Exchange receipts")
    shutil.copyfile(directory / "results.json", REPORT / "exchange.json")
    return {"tests": count, "passed": count, "transport": result["transport"], "game": False}


def find_cmake():
    # Direct local runs use the same compiler as maintain.ps1.
    if os.environ.get("CMAKE_EXE") or shutil.which("cmake"):
        return
    vswhere = Path(os.environ["ProgramFiles(x86)"]) / "Microsoft Visual Studio/Installer/vswhere.exe"
    location = subprocess.check_output(
        [vswhere, "-latest", "-products", "*", "-version", "[17.0,18.0)", "-requires",
         "Microsoft.VisualStudio.Component.VC.Tools.x86.x64", "-property", "installationPath", "-utf8"],
        encoding="utf-8-sig", timeout=30).strip()
    require(location, "Visual Studio 2022 CMake and x64 C++ tools are required")
    os.environ["CMAKE_EXE"] = str(Path(location) / "Common7/IDE/CommonExtensions/Microsoft/CMake/CMake/bin/cmake.exe")


def main():
    require(BUILD.resolve() == BUILD and REPORT.resolve() == REPORT, "Redirected regression output")
    REPORT.mkdir(parents=True, exist_ok=True)
    summary = BUILD / "regression.json"
    summary.unlink(missing_ok=True)  # A failed run cannot inherit a prior success.
    modules = discover()
    build = read(ROOT / "version.json")["build"]
    protocol = (ROOT / "mcp-server/dist/protocol.js").read_text(encoding="utf-8")
    exchange = (ROOT / "m56/exchange/Exchange.cs").read_text(encoding="utf-8-sig")
    require(f'const buildId = "{build}"' in protocol and f'const string Build = "{build}"' in exchange,
            "Rebuild the MCP and check Exchange before testing this version")
    with tempfile.TemporaryDirectory(prefix="checks-", dir=BUILD) as temp:
        scratch = Path(temp)
        node = run_node(modules, scratch, build)
        print("Running native Release suites", flush=True)
        find_cmake()
        work = BUILD / "checks-native"
        native = run_native(ROOT, work)
        require(native["build"] == build, "Mismatched native receipt build")
        for name in native["evidence"]:
            (REPORT / name).parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(work / name, REPORT / name)
        exchange = run_exchange(build, scratch)
    # Cross-check the independently maintained scenario IDs. A removed P1
    # add_test entry must fail even when the C++ file still compiles.
    cases = read(HERE / "acceptance.json")["cases"]
    for runner, actual in (("node", set(node)), ("native", set(native["ids"])), ("exchange", {"exchange"})):
        expected = {test for case in cases if case["runner"] == runner for test in case["tests"]}
        require(actual == expected, f"{runner} acceptance IDs differ: {sorted(actual ^ expected)}")
    require(read(ROOT / "version.json")["build"] == build, "Build changed during regression")
    data = {"build": build, "node": node, "native": native, "exchange": exchange}
    summary.write_text(json.dumps(data, indent=2) + "\n", encoding="utf-8")
    print(f"Passed {sum(row['tests'] for row in node.values())} Node tests, "
          f"{len(native['ids'])} CTest cases and {exchange['tests']} Exchange checks. See {summary}")


if __name__ == "__main__":
    main()
