"""Release CTest discovery, execution receipts and paired native compatibility."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import xml.etree.ElementTree as ET


def require(condition, message):
    if not condition:
        raise RuntimeError(message)


def read(path):
    return json.loads(path.read_text(encoding="utf-8-sig"))


def registered(root, native):
    """Check compiled inputs and commands, including Release assertions."""
    inputs = [s for s in read(root / "maintenance/tests.json") if s.endswith(".cpp")]
    sources = {s.relative_to(root).as_posix() for s in (root / "scripts").glob("test*.cpp")}
    require(sources and sorted(sources) == sorted(inputs), "Missing, duplicate or unregistered native test source")
    targets, names = set(), []
    for test in read(native / "ctest-tests.json")["tests"]:
        name = test["name"]
        command, *args = test["command"]
        target = "paired_protocol" if name.startswith("P1_") else name
        expected = native / "Release" / (target + ".exe")
        options = {p["name"]: p["value"] for p in test["properties"]}
        require(name and name not in names and test.get("config") == "Release",
                f"Invalid, duplicate or non-Release test {name}")
        require(not options.get("DISABLED") and 0 < options.get("TIMEOUT", 0) <= 45,
                f"Disabled test or missing timeout for {name}")
        require(Path(command).resolve() == expected and expected.is_file() and
                args == ([name[3:]] if name.startswith("P1_") else []), f"Unexpected CTest command for {name}")
        names.append(name)
        targets.add(target)
    require("P1_discovery" in names and {f"scripts/test_m56_{n}.cpp" for n in targets} == sources,
            "Empty or incomplete native CTest discovery")
    for target in targets:
        project = ET.parse(native / f"{target}.vcxproj")
        groups = [g for g in project.findall("{*}ItemDefinitionGroup") if "Release|x64" in g.get("Condition", "")]
        require(len(groups) == 1, f"Missing x64 Release compiler group for {target}")
        undef = groups[0].findtext("{*}ClCompile/{*}UndefinePreprocessorDefinitions", "")
        require("NDEBUG" in undef.split(";"), f"Release assertions disabled for {target}")
        if target == "paired_protocol":
            definitions = groups[0].findtext("{*}ClCompile/{*}PreprocessorDefinitions", "")
            require("M56_PRODUCTION" in definitions.split(";"), "Missing production paired code")
        units = {Path(x.get("Include")).resolve() for x in project.findall("{*}ItemGroup/{*}ClCompile")}
        require(root / f"scripts/test_m56_{target}.cpp" in units, f"Test source missing from {target}")
    return names


def receipts(path, names, build):
    suite = ET.parse(path).getroot()
    require(suite.tag == "testsuite" and int(suite.get("tests", 0)) == len(names) and names and
            all(int(suite.get(field, 0)) == 0 for field in ("failures", "skipped", "disabled", "errors")),
            "Missing or failed CTest suite")
    seen, paired = [], []
    for test in suite.findall("testcase"):
        name = test.get("name")
        require(name in names and name not in seen and test.get("status") == "run" and
                all(test.find(tag) is None for tag in ("skipped", "failure", "error")), f"Invalid CTest result for {name}")
        seen.append(name)
        output = test.findtext("system-out", "").strip()
        if not name.startswith("P1_"):
            require(output.startswith(("PASS ", name + ": ")), f"No native test receipt for {name}")
            continue
        row = json.loads(output)
        require(row["id"] == name and row["build"] == build and type(row["checks"]) is int and row["checks"] > 10 and
                row["evidence"] == "two_rounds_offline_game_fixtures" and isinstance(row["trace"], list) and
                row["trace"] and all(s.get("stage") and s.get("host") and s.get("peer") for s in row["trace"]),
                f"Incomplete paired evidence or wrong build for {name}")
        paired.append(row)
    require(set(seen) == set(names) and paired, "CTest discovery differs from executed cases")
    return seen, paired


def catalogue(root, native, build):
    """Replay the old policy exactly, plus the two declared 1.8 actions."""
    baseline = read(root / "maintenance/baseline-170.json")
    prior, current = baseline["native"], read(native / "catalogue.json")
    count = 0
    for doc, identity in ((prior, baseline["build"]), (current, build)):
        require(doc.pop("build") == identity, "Unexpected native catalog build")
        for phase in ("before", "full", "released", "limited"):
            for side in ("host", "peer"):
                actions = doc[phase][side]["actions"]
                require(actions, f"No {phase} actions for {side}")
                for name, action in actions.items():
                    require(action.pop("build_id") == identity, f"Build mismatch at {phase}/{side}/{name}")
                if doc is current:
                    count += len(actions)
    additions = [("order_military_action", "set_home_base"), ("set_domain_control", "set_system_restriction"),
                 ("set_domain_control", "auto_research")]
    names = [name for _, name in additions]
    require(current["action_profile_keys"] == prior["action_profile_keys"] + names,
            "Only append the reviewed capability bits, never renumber an existing grant")
    prior["action_profile_keys"] += names
    for phase in ("before", "full", "released", "limited"):
        for side in ("host", "peer"):
            for method, name in additions:
                new = current[phase][side]["actions"][method]
                old = prior[phase][side]["actions"][method]
                for field in ("supported_actions", "granted_actions"):
                    if field not in old:
                        continue
                    expected = int(field == "supported_actions" or (side == "host" and phase in ("full","released")))
                    require(new.get(field, []).count(name) == expected, f"Incorrect {name} in {phase}/{side}/{field}")
                    if expected:
                        new[field].remove(name)
    # JSON distinguishes e.g. false and 0, which Python otherwise equates.
    diff = [key for key in sorted(set(prior) | set(current))
            if key not in prior or key not in current or
            json.dumps(prior[key], sort_keys=True) != json.dumps(current[key], sort_keys=True)]
    require(not diff, f"Native Host/Peer baseline changed in {diff}")
    return {"build": baseline["build"], "profile": current["profile"], "actions_compared": count, "added": names,
            "method_families": len(current["methods"]), "profile_bits": len(current["action_profile_keys"]),
            "wire_keys": len(current["wire_keys"]), "host_grants": len(current["full"]["host"]["granted_methods"])}


def run_native(root: Path, work: Path) -> dict:
    root, work = Path(root).resolve(), Path(work).resolve()
    native = work / "native"
    native.mkdir(parents=True, exist_ok=True)
    cmake = shutil.which(os.environ.get("CMAKE_EXE") or "cmake")
    require(cmake, "Set CMAKE_EXE to the Visual Studio CMake executable")
    ctest = [Path(cmake).with_name("ctest.exe"), "--test-dir", native, "-C", "Release"]
    build = read(root / "version.json")["build"]
    # MSBuild disables reliable incremental builds under %TEMP%. Keep the
    # temporary compiler files beside the build tree, not above it.
    scratch = work / "native-tmp"
    scratch.mkdir(exist_ok=True)
    env = dict(os.environ, TEMP=str(scratch), TMP=str(scratch), TMPDIR=str(scratch))

    def run(args, timeout, output=None):
        if output:
            with (native / output).open("wb") as stream:
                subprocess.run(args, cwd=root, env=env, check=True, timeout=timeout, stdout=stream)
        else:
            subprocess.run(args, cwd=root, env=env, check=True, timeout=timeout)

    run([cmake, "-S", root / "maintenance/native", "-B", native, "-G", "Visual Studio 17 2022", "-A", "x64"], 180)
    run([cmake, "--build", native, "--config", "Release", "--parallel", "2", "--", "/nr:false"], 1200)
    run([*ctest, "--show-only=json-v1"], 45, "ctest-tests.json")
    names = registered(root, native)
    run([*ctest, "--output-on-failure", "--no-tests=error", "--test-output-size-passed", "100000",
         "--test-output-size-failed", "100000", "--output-junit", "results.xml"], 900)
    ids, paired = receipts(native / "results.xml", names, build)
    (native / "paired.json").write_text(json.dumps(paired, indent=2) + "\n", encoding="utf-8")
    run([native / "Release/paired_protocol.exe", "--catalogue"], 45, "catalogue.json")
    return {"ids": ids, "build": build, "config": "Release", "baseline": catalogue(root, native, build),
            "paired": {"cases": len(paired), "checks": sum(row["checks"] for row in paired)},
            "evidence": ["native/" + f for f in ("ctest-tests.json", "results.xml", "paired.json", "catalogue.json")]}
