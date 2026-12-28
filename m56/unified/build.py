"""Produce a standalone installer, launcher package and public source archive.

From the project root, after the Release DLL, Exchange and MCP dist builds:
    python -B m56/unified/build.py --node-root <Windows x64 Node distribution>

--validate-isolated uses a local community launcher and an optional previous package.
"""
import argparse
import configparser
import csv
import json
import os
from pathlib import Path as P
import re
import struct
import subprocess
import tempfile
from threading import Timer
from time import perf_counter
from zipfile import ZipFile, ZIP_DEFLATED

ROOT = P(__file__).resolve().parents[2]
SCRIPTS = ROOT / "m56/unified"
PROGRAMS = P(os.environ.get("LOCALAPPDATA", P.home() / "AppData/Local")) / "Programs"
LAUNCHER = PROGRAMS / "Stellaris Launcher"
PLUGIN = "stellaris-ai-player"
DLL = "stellaris_ai_player.dll"
import sys
sys.path.insert(0, str(ROOT / "maintenance"))
import version
EXCHANGE = "exchange/Exchange.exe"
HOST_MODULES = ("Host-Control.mjs", "Host-DSH.mjs", "Host-Session.mjs", "Host-Presets.mjs", "Host-Design.mjs", "Host-Journal.mjs")
UNIFIED_FILES = (*HOST_MODULES, "Host-Control.cmd", "Host-DSH.cmd", "Remove-DSH.cmd", "Host-Status.cmd",
                 "3-Pair.cmd", "3a-Ticket.cmd", "4-Run.cmd", "README.zh-CN.md")
MCP_FILES = ("P0.mjs", "package.json", "protocol.json", "package-lock.json")
LICENSE_FILES = ("NOTICE.md", "Abseil-Apache-2.0.txt", "MinHook-AUTHORS.txt", "MinHook-BSD.txt",
                 "nlohmann-json-MIT.txt", "Yidhar-stellaris-mcp-MIT.txt")
DEFAULT_INI = "defaults/stellaris_ai_player.ini"


def check(condition, message):
    if not condition:
        raise ValueError(message)


def read(path):
    return json.loads(path.read_text("utf-8-sig"))


def filelist(folder):
    check(folder.is_dir() and not folder.is_symlink() and not folder.is_junction(), folder)
    for directory, dirs, files in folder.walk():
        for name in [*dirs, *files]:
            path = directory / name
            check(not path.is_symlink() and not path.is_junction(), path)
        for name in files:
            yield directory / name


def check_binary(data, name):
    offset = struct.unpack_from("<I", data, 60)[0]
    check(data[:2] == b"MZ" and data[offset:offset+6] == b"PE\0\0\x64\x86"
          and struct.unpack_from("<H", data, offset+24)[0] == 0x20b, name)


def node_files(explicit):
    # Only package an explicitly chosen Windows distribution. Neither PATH
    # nor a private Desktop installation is an implicit redistribution source.
    selected = explicit or os.environ.get("STELLARIS_AI_NODE_ROOT")
    if selected:
        base = P(selected).absolute()
        check(base.resolve() == base and "deepseek harness" not in {p.casefold() for p in base.parts},
              "use an independent Node.js distribution")
        for exe in (base / "node.exe", base / "bin/node.exe"):
            if exe.is_file() and exe.resolve() == exe and (base / "LICENSE").is_file():
                return exe, base / "LICENSE"
    raise ValueError("Pass --node-root for a Windows x64 Node.js directory containing node.exe and LICENSE")


def check_distribution_inputs():
    # A live profile or pairing file must never become the default on a
    # different machine. Review new settings explicitly before distributing.
    defaults = ROOT / "plugin" / DEFAULT_INI
    config = configparser.ConfigParser(interpolation=None)
    config.read_string(defaults.read_text("utf-8-sig"))
    shape = {"player": {"mode", "display_name"}, "mcp": {"tool_mode", "manage_dsh_registration"},
             "performance": {"main_thread_budget_ms", "default_page_size"},
             "connection": {"request_timeout_ms", "reconnect_interval_ms", "max_reconnect_interval_ms"},
             "log": {"enabled"}, "clock": {"tactical_heartbeat_days", "wartime_micro_pause"}}
    check(not config.defaults() and {s: set(config[s]) for s in config.sections()} == shape,
          "unexpected plugin default settings")
    check(dict(config["player"]) == {"mode": "auto", "display_name": "DSH"} and
          dict(config["mcp"]) == {"tool_mode": "compact", "manage_dsh_registration": "false"} and
          config["clock"]["wartime_micro_pause"] == "false", "defaults must be neutral and opt-in")
    check(all(re.fullmatch(r"[0-9]+|true|false", v) for s in ("performance", "connection", "log", "clock")
              for v in config[s].values()), "unexpected plugin default value")
    manifest = read(ROOT / "plugin/stl-plugin.template.json")
    check(set(manifest) == {"schema", "id", "name", "version", "description", "dll", "game", "load", "config", "homepage", "update"} and
          manifest["name"] == "Stellaris AI Player" and
          manifest["homepage"] == "https://github.com/WDRSJ/stellaris-ai-player" and
          manifest["update"] == {"github": "WDRSJ/stellaris-ai-player", "asset": "Stellaris-AI-Player-v*-Launcher.zip"} and
          manifest["config"] == [{"file": P(DEFAULT_INI).name, "default": DEFAULT_INI,
                                   "title": "Stellaris AI Player", "substitute": False}],
          "unexpected launcher configuration")
    lock = read(ROOT / "mcp-server/package-lock.json")["packages"]
    package = read(ROOT / "mcp-server/package.json")
    for field in ("dependencies", "devDependencies"):
        check(package.get(field) == lock[""].get(field), f"outdated package-lock {field}")
    for key, item in lock.items():
        if not key:
            continue
        check(re.fullmatch(r"(?:node_modules/(?:@[A-Za-z0-9_.-]+/)?[A-Za-z0-9_.-]+/)*"
                           r"node_modules/(?:@[A-Za-z0-9_.-]+/)?[A-Za-z0-9_.-]+", key)
              and ".." not in P(key).parts and not item.get("link")
              and re.fullmatch(r"https://registry\.npmjs\.org/[A-Za-z0-9._@%+/-]+\.tgz", item.get("resolved", "")),
              f"review non-registry dependency {key}")
    return lock


def runtime_member(path):
    # Keep package metadata, code, JSON data and all original legal notices.
    # Avoid local dotfiles, compiler output maps, fixtures and example apps.
    parts = [s.casefold() for s in path.parts]
    if any(s.startswith(".") or s == "node_modules" for s in parts):
        return False
    if re.fullmatch(r"(?:licen[cs]e|notice|copying|authors)(?:[.-][a-z0-9_.-]+)?", parts[-1]):
        return True
    if {"test", "tests", "__tests__", "fixture", "fixtures", "example", "examples"}.intersection(parts[:-1]):
        return False
    return path.suffix.lower() in {".js", ".mjs", ".cjs", ".json", ".wasm"}


def verify_module_closure(files):
    # TypeScript does not copy the recipe. Relative imports also cross from
    # the Host helpers into dist. Check every production module in the payload.
    import_pattern = r'''(?:\bfrom\s*|\bimport\s*(?:\(\s*)?|\bnew URL\(\s*)["'](\.{1,2}/[^"']+)["']'''
    for name, data in files.items():
        if not (name in HOST_MODULES or name == "mcp-server/P0.mjs" or name.startswith("mcp-server/dist/")):
            continue
        for path in re.findall(import_pattern, data.decode("utf8")):
            # These are archive members, not a request to traverse a local
            # dist, logs or configuration directory while exporting source.
            resolved = P(os.path.normpath(ROOT / P(name).parent / path))
            check(resolved.is_relative_to(ROOT), f"module outside package: {name} -> {path}")
            relative = resolved.relative_to(ROOT).as_posix()
            if not path.endswith("/") and relative not in {"config/stellaris_ai_player.ini", "local-m56/consumer.json"}:
                check(relative in files, f"missing module: {name} -> {path}")


def check_profile_layout():
    # The DLL owns action semantics. Exchange and the offline reader must
    # transport an append-only map without clipping words or granting bits.
    header = (ROOT / "bridge/include/core/p0_action_profiles.hpp").read_text("utf8")
    cs = (ROOT / "m56/exchange/Exchange.cs").read_text("utf8")
    py = (ROOT / "m56/current/paired_report.py").read_text("utf8")
    block = re.search(r'original\s*=\s*std::to_array<std::string_view>\(\{([^}]+)\}', header)
    check(block, "missing native action registry")
    keys = re.findall(r'"([A-Za-z0-9_]+)"', re.sub(r"//[^\n]*", "", block[1]))
    domain = (ROOT / "bridge/include/domains/galactic_actions.hpp").read_text("utf8")
    community = re.search(r'\bActions\s*\{([^}]+)\}', domain)
    boundary = re.search(r'\binitialCommunity\s*=\s*(\d+)', header)
    extra = re.findall(r'all\[i\+\+\]\s*=\s*"([A-Za-z0-9_]+)"', header)
    check(community and boundary and extra == ["retrofit_fleet_template", "create_ship_design_from_hull",
                                               "set_home_base", "set_system_restriction", "auto_research", "rift_event_archive", "war_invitation"],
          "unknown native profile extension")
    # Add new bits after the extended community registry. Moving either
    # extension across the second loop would change the meaning of older bits.
    check(header.index('"retrofit_fleet_template"') < header.index("k=initialCommunity;") <
          header.index('"create_ship_design_from_hull"'), "native profile bit order changed")
    actions = re.findall(r'"([A-Za-z0-9_]+)"', re.sub(r"//[^\n]*", "", community[1]))
    split = int(boundary[1])
    check(keys and split == 12 and len(actions) >= split, "missing community action prefix")
    # The header also appends the domain registry between these two
    # literals. Count its real bits for both transport and archive readers.
    domain_source = (ROOT / "bridge/include/core/additional_actions.hpp").read_text("utf8")
    names = re.search(r"\bnames\s*\{([^}]+)\}", domain_source)
    check(names and header.index('"auto_research"') < header.index("for(auto name:additional::names)") <
          header.index('"rift_event_archive"'), "missing or reordered domain action profiles")
    appended = re.findall(r'"([A-Za-z0-9_]+)"', re.sub(r"//[^\n]*", "", names[1]))
    check(appended, "empty domain action profiles")
    keys.extend(actions[:split] + extra[:1] + actions[split:] + extra[1:-2] + appended + extra[-2:])
    check(len(keys) == len(set(keys)), "duplicate native action profile")
    prefix = int(re.search(r"legacyWords\s*=\s*(\d+)", header)[1])
    low, high = (int(re.search(name + r"\s*=\s*(\d+)", cs)[1])
                 for name in ("ProfilePrefixWords", "ProfileWireWords"))
    limits = tuple(int(re.search(name + r"\s*=\s*(\d+)", py)[1])
                   for name in ("PROFILE_PREFIX_WORDS", "PROFILE_WIRE_WORDS"))
    check(limits == (low, high) and prefix == low and low <= (len(keys)+31)//32 <= high,
          "native action profile exceeds the transport or archive envelope")


def guide_bytes(data, manifest):
    text = data.decode("utf-8-sig")
    version = manifest["version"]
    build = read(ROOT / "version.json")["build"]
    text, headings = re.subn(r"(?m)^(# .*? · )\d+\.\d+\.\d+(?=\r?$)", r"\g<1>" + version, text)
    check(headings >= 2 and re.fullmatch(r"\d+\.\d+\.\d+", version), "review field guide headings")
    return re.sub(r"(?m)^# M5\.6-p0-[0-9]{8}\.[0-9]+ ", "# " + build + " ", text).encode("utf-8")


def collect(manifest, build, node_root=None):
    folder = ROOT / "build" / build.removeprefix("M5.6-")
    mcp = ROOT / "mcp-server"
    files = {}
    # The transport validates the same domain bits that the DLL publishes.
    # A mismatched ceiling would reject both peers before any order.
    header = (ROOT / "bridge/include/core/p0_business.hpp").read_text("utf8")
    bits = [int(i) for i in re.findall(r"1u?\s*<<\s*(\d+)", header)]
    names = re.search(r"array names\{([^}]+)",header)[1].count('"')//2
    # A full uint32 mask cannot use 1u << 32 in C++. Bits 0..1
    # remain reserved for the existing research and construction paths.
    full = re.search(r"unsigned mask\s*=\s*~3u;",header)
    bounded = re.search(r"unsigned mask=\(1u?<<(\d+)\)-4",header)
    check(bool(full) != bool(bounded), "missing or ambiguous domain layout")
    declared = 32 if full else int(bounded[1])
    ceiling = (1 << declared)-1
    check(names+2<=declared and max(bits)==(31 if full else declared)
          and (not full or 'marketOrders=1u<<31' in header), "unexpected domain layout")
    transport = (ROOT / "m56/exchange/Exchange.cs").read_text("utf8")
    limit = re.search(r'UInt\(o\["adapters"\],(0x[0-9a-fA-F]+|\d+)\);',transport)
    check(limit and int(limit[1],0)>=ceiling and ceiling<2**32, "Exchange adapter ceiling too low")

    def add(path, name=None):
        name = name or path.name
        check(name not in files and path.is_file() and not path.is_symlink(), path)
        data = path.read_bytes()
        if name.endswith(".cmd"):
            data = data.replace(b"\r\n", b"\n").replace(b"\n", b"\r\n")
        files[name] = data

    add(ROOT / "plugin/stl-plugin.template.json", "stl-plugin.json")
    add(folder / "x64/bin/Release" / DLL)
    add(folder / EXCHANGE, EXCHANGE)
    node, license_file = node_files(node_root)
    add(node, "runtime/node.exe")
    add(license_file, "runtime/LICENSE")
    for name in (DLL, EXCHANGE, "runtime/node.exe"):
        check_binary(files[name], name)
    check(build.encode() in files[DLL] and b"unified.json" in files[DLL].replace(b"\0", b""), "DLL lacks unified build support")
    check(build.encode("utf-16le") in files[EXCHANGE] and "--unified".encode("utf-16le") in files[EXCHANGE], "incorrect Exchange")
    check(b"Copyright Node.js contributors" in files["runtime/LICENSE"], "missing Node license")
    add(ROOT / "LICENSE")
    add(ROOT / "plugin" / DEFAULT_INI, DEFAULT_INI)
    for name in LICENSE_FILES:
        add(ROOT / "THIRD-PARTY-LICENSES" / name, "THIRD-PARTY-LICENSES/" + name)
    for name in UNIFIED_FILES:
        add(SCRIPTS / name)
    guide = "现场操作单.md"
    add(ROOT / "m56/package" / guide)
    files[guide] = guide_bytes(files[guide], manifest)
    for name in MCP_FILES:
        add(mcp / name, "mcp-server/" + name)
    dist = list(filelist(mcp / "dist"))
    sources = {p.relative_to(mcp / "src").with_suffix(".js") for p in (mcp / "src").rglob("*.ts")
               if not p.name.endswith(".d.ts")}
    check(sources == {p.relative_to(mcp / "dist") for p in dist}, "stale dist")
    for path in dist:
        add(path, path.relative_to(ROOT).as_posix())
    for name in ("mcp-server/dist/protocol.js", "mcp-server/P0.mjs"):
        check(build.encode("ascii") in files[name], f"stale {name}")
    verify_module_closure(files)
    lock = check_distribution_inputs()
    count = 0
    for key, item in lock.items():
        if not key or item.get("dev"):
            continue
        folder = mcp / key
        package = read(folder / "package.json")
        check(folder.resolve() == folder and package["name"] == key.rsplit("node_modules/", 1)[-1]
              and package["version"] == item["version"], key)
        count += 1
        for path in filelist(folder):
            if runtime_member(path.relative_to(folder)):
                add(path, path.relative_to(ROOT).as_posix())
        check(any(k.startswith("mcp-server/" + key + "/") and
                  re.match(r"(?i)^(?:licen[cs]e|copying)(?:[.-]|$)", k[len("mcp-server/" + key + "/"):])
                  for k in files), f"missing license for {key}")
    files["unified.json"] = (json.dumps(dict(build_id=build, protocol_version=1, dll_bytes=len(files[DLL])),
                                         separators=(",", ":")) + "\n").encode("ascii")
    forbidden = {"m56-private", "m56-store", "local-m56", "host.json", "peer.json", "consumer.json",
                 "config", "logs", ".env", "candidate.json", "role.txt", "m56-run.json", "m56-install.json",
                 "restore-b.cmd", "m51-observe.enabled", "launch.yml"}
    private = str(P.home())
    patterns = [s.encode(enc) for s in (private, private.replace("\\", "/"), private.replace("\\", "\\\\"))
                for enc in ("utf8", "utf-16le")]
    for name, data in files.items():
        path = P(name.lower())
        check(not path.is_absolute() and ".." not in path.parts and not forbidden.intersection(path.parts), name)
        check(path.suffix not in {".sav", ".log", ".jsonl", ".pfx", ".pem", ".pdb", ".tmp", ".key", ".obj", ".zip"}, name)
        check(path.suffix not in {".dll", ".exe"} or name in (DLL, EXCHANGE, "runtime/node.exe"), name)
        check(not any(p in data for p in patterns), f"local path in {name}")
    check(manifest["config"][0]["default"] in files and len(files) == len({s.lower() for s in files}), "invalid file set")
    return files, count


def archive(root, files, build):
    output = root / (version.asset_prefix(version.read_version()) + "-Launcher.zip")
    with ZipFile(output, "x", ZIP_DEFLATED, compresslevel=3) as z:
        for name, data in sorted(files.items()):
            z.writestr(PLUGIN + "/" + name, data)
    with ZipFile(output) as z:
        check(z.namelist() == [PLUGIN + "/" + name for name in sorted(files)], "archive names")
        for name, data in files.items():
            check(z.read(PLUGIN + "/" + name) == data, name)
        z.extractall(root / "unpacked")
    with (root / "launcher-files.csv").open("x", newline="", encoding="utf-8-sig") as f:
        csv.writer(f).writerows([["name","bytes"], *[[k,len(v)] for k,v in sorted(files.items())]])
    return output


def source_closure(files):
    roots = ("bridge/include", "third_party/minhook/include", "third_party/nlohmann_json/include")

    def present(path):
        absolute = P(os.path.normpath(ROOT / path))
        return absolute.is_relative_to(ROOT) and absolute.relative_to(ROOT).as_posix() in files

    # Account for sources expanded by CMake variables and quoted paths.
    for cmake in ("CMakeLists.txt", "bridge/CMakeLists.txt"):
        text = files[cmake].decode("utf-8-sig")
        text = text.replace("$" + "{MINHOOK_DIR}/", "third_party/minhook/")
        for unit in re.findall(r'(?:^|[\s"(])([./A-Za-z0-9_-]+\.(?:cpp|asm|c))(?=[\s")]|$)', text):
            check(present(P(cmake).parent / unit), f"missing CMake source {unit}")

    # Resolve private headers relative to the including unit first, then via
    # the same include paths as the native build. Generated wire_config.hpp
    # has one authoritative template and requires the protocol file.
    for path, data in files.items():
        if P(path).suffix.lower() not in {".cpp", ".c", ".inc", ".hpp", ".h", ".inl"}:
            continue
        source = data.decode("utf-8-sig")
        includes = re.findall(r'(?m)^\s*#\s*include\s*"([^"]+)"', source)
        includes += re.findall(r'(?m)^\s*#\s*include\s*<((?:nlohmann/[^>]+|MinHook\.h))>', source)
        for ref in includes:
            if ref == "ipc/wire_config.hpp":
                check("bridge/include/ipc/wire_config.hpp.in" in files and "mcp-server/protocol.json" in files,
                      "missing generated wire header inputs")
            else:
                check(any(present(folder / ref) for folder in (P(path).parent, *map(P, roots))),
                      f"missing include {path} -> {ref}")

    # A fresh checkout has no dist folder. Project the names tsc emits for
    # each source so URL-based Host helpers are checked in both directions.
    projection = {name.removeprefix("m56/unified/"): data for name, data in files.items()
                  if name.startswith(("m56/unified/", "mcp-server/"))}
    for name, data in files.items():
        if name.startswith("mcp-server/src/") and name.endswith(".ts") and not name.endswith(".d.ts"):
            projection["mcp-server/dist/" + name[len("mcp-server/src/"):-3] + ".js"] = data
    verify_module_closure(projection)


def public_sources():
    check_profile_layout()
    check_distribution_inputs()
    # Closed list of production roots and explicitly named non-library files.
    # A personal checkout can contain untracked handoff notes, old releases,
    # evidence, test captures and tool profiles. None is a source of truth here.
    paths = {
        "LICENSE", "CMakeLists.txt", "bridge/CMakeLists.txt", "bridge/include/ipc/wire_config.hpp.in",
        "m51/observer.cpp", "m51/snapshot.cpp", "m51/snapshot.hpp", "m51/profile.hpp",
        "m51/observed_build.hpp", "m51/observed_command.hpp", "m51/sync_guard.hpp",
        "m56/build.ps1", "m56/exchange/Exchange.cs", "m56/exchange/build.ps1",
        "m56/current/paired_report.py", "m56/package/现场操作单.md",
        "m56/unified/build.py", "m56/unified/InstallPlugin.cs", "m56/unified/InstallPlugin.manifest",
        "m56/unified/BUILD.md", "mcp-server/tsconfig.json",
        "plugin/stl-plugin.template.json", "plugin/defaults/stellaris_ai_player.ini",
        "third_party/minhook/AUTHORS.txt", "third_party/minhook/LICENSE.txt",
        "third_party/nlohmann_json/LICENSE.MIT",
    }
    meta = {".github/workflows/release.yml", ".gitattributes", ".gitignore"}
    tests = read(ROOT / "maintenance/tests.json")
    check(isinstance(tests,list) and all(t == "maintenance/native/CMakeLists.txt" or re.fullmatch(
        r"(?:mcp-server/test|scripts|m56/exchange)/[A-Za-z0-9_.-]+\.(?:mjs|cs|cpp|js|ts|hpp|py|json)", t)
        for t in tests), "review regression sources")
    paths.update(tests)
    paths.update(meta)
    paths.update({"AGENTS.md", "README.md", "version.json", "maintain.ps1", "MAINTENANCE.md",
                  "docs/Player-Guide.zh-CN.html", "docs/Player-Guide.en.html",
                  "docs/MCP-Quickstart.md", "docs/MCP-Quickstart-EN.md", "docs/DEVELOPER-OVERVIEW.md", "maintenance/guides.py",
                  "maintenance/version.py", "maintenance/compat.py", "maintenance/COMPAT.md",
                  "maintenance/regression.py", "maintenance/tests.json", "maintenance/live.py",
                  "maintenance/release.py", "maintenance/clean.py", "maintenance/changes.json",
                  "maintenance/acceptance.py", "maintenance/session_receipts.py", "maintenance/acceptance.json", "maintenance/baseline-170.json", "maintenance/baseline.mjs",
                  "docs/stellaris-ai-player/SKILL.md", "docs/actions/README.md", "docs/actions/ogas.json",
                  "docs/upstream/README.md", "maintenance/native_checks.py", "docs/upstream/sources.json", "maintenance/installer_matrix.py", "maintenance/product.mjs",
                  "maintenance/packaged-client.mjs", "maintenance/game-boundary.mjs"})
    paths.update("m56/unified/" + name for name in UNIFIED_FILES)
    paths.update("mcp-server/" + name for name in MCP_FILES)
    paths.update("THIRD-PARTY-LICENSES/" + name for name in LICENSE_FILES)
    for folder, extensions in {
            "bridge/include": {".h", ".hpp", ".inc", ".inl"},
            "bridge/src": {".cpp", ".c", ".asm", ".h", ".hpp", ".inc", ".inl"},
            "mcp-server/src": {".ts"},
            "third_party/minhook/include": {".h"},
            "third_party/minhook/src": {".c", ".h"},
            "third_party/nlohmann_json/include": {".hpp", ".h"},
    }.items():
        for path in filelist(ROOT / folder):
            if path.suffix.lower() in extensions:
                paths.add(path.relative_to(ROOT).as_posix())
    files = {}
    blocked = {"build", "node_modules", "dist", "release", "evidence", "logs", "config",
               "out", "runtime", "bin", "obj", "test", "tests", "backup", "private", "fixtures", "captures"}
    local = str(P.home())
    markers = {local, local.replace("\\", "/"), local.replace("\\", "\\\\")}
    for name in sorted(paths):
        path = ROOT / name
        check(path.is_file() and path.resolve() == path and path.is_relative_to(ROOT)
              and (name in meta or name in tests or not any(x.startswith(".") or x.lower() in blocked for x in P(name).parts))
              and not re.search(r"(?i)(?:^|[/._-])(?:backup|bak|orig|copy|private|secret|fixture|tmp)(?:[/._-]|$)", name),
              f"review non-production file {name}")
        data = path.read_bytes()
        check(not any(s.encode("utf8").lower() in data.lower() for s in markers if len(s) > 3),
              f"profile path in {name}")
        check(not re.search(rb"(?i)\b[a-z]:[/\\]+(?:users|steamLibrary|documents and settings)[/\\]+", data),
              f"machine-specific path in {name}")
        check(not re.search(rb"-----BEGIN (?:[A-Z ]+ )?PRIVATE KEY-----", data), f"private material in {name}")
        files[name] = data
    check(len(files) == len({s.casefold() for s in files}), "case-colliding source paths")
    source_closure(files)
    guide = "m56/package/现场操作单.md"
    manifest = json.loads(files["plugin/stl-plugin.template.json"].decode("utf-8-sig"))
    files[guide] = guide_bytes(files[guide], manifest)
    return files


def source_archive(root):
    files = public_sources()
    output = root / "source.zip"
    with ZipFile(output, "x", ZIP_DEFLATED, compresslevel=6) as z:
        for name, data in sorted(files.items()):
            z.writestr(name, data)
    with ZipFile(output) as z:
        check(z.namelist() == sorted(files), "public source list differs")
        check(all(z.read(k) == data for k, data in files.items()), "public source bytes differ")
    return {"files": len(files), "compiled_mcp_files": 0, "archive_checked_by_bytes": True}


def standalone(root, launcher_zip, files, build):
    # Keep installer and launcher payloads identical. No bootstrap downloader,
    # previous installation, Desktop resources or machine-local PowerShell policy.
    index = root / "payload.tsv"
    with index.open("x", encoding="utf8", newline="\n") as out:
        for name, data in sorted(files.items()):
            check("\t" not in name and "\n" not in name and "\r" not in name, name)
            out.write(f"{len(data)}\t{name}\n")
    compiler = P(os.environ["SystemRoot"]) / "Microsoft.NET/Framework64/v4.0.30319/csc.exe"
    check(compiler.is_file(), "Windows .NET Framework x64 C# compiler required")
    output = root / (version.asset_prefix(version.read_version()) + "-Setup.exe")
    check(not output.exists(), "installer already exists")
    subprocess.run([compiler, "/nologo", "/platform:x64", "/target:exe", "/optimize+", "/warnaserror+",
                    "/checked+", "/codepage:65001", "/r:System.IO.Compression.dll", "/r:System.Web.Extensions.dll",
                    "/win32manifest:" + str(SCRIPTS / "InstallPlugin.manifest"),
                    "/resource:" + launcher_zip.name + ",Plugin.zip", "/resource:payload.tsv,Plugin.tsv",
                    "/out:" + output.name, SCRIPTS / "InstallPlugin.cs"], cwd=root, check=True, timeout=240)
    data = output.read_bytes()
    check_binary(data, output.name)
    check(launcher_zip.read_bytes() in data and index.read_bytes() in data, "installer resources differ")
    check(all(str(P.home()).encode(enc) not in data for enc in ("utf8", "utf-16le")), "local path in installer")
    return {"installer": output.name, "bytes": len(data), "embedded_payload_checked": True, "executed": False}


def environment(root):
    env = {k:v for k,v in os.environ.items() if not k.startswith(("NODE_", "STL_", "DSH_", "STELLARIS_AI_"))}
    for key, sub in dict(APPDATA="roaming", LOCALAPPDATA="local", STL_PLUGINS_DIR="plugins", USERPROFILE="user",
                         TEMP="tmp", TMP="tmp", DSH_HOME="dsh").items():
        path = root / sub
        path.mkdir(exist_ok=True)
        check(path.resolve().parent == root, path)
        env[key] = str(path)
    env.update(STL_NO_STATS="1", STL_SITE="http://127.0.0.1:1", STL_PLUGIN_MIRROR="http://127.0.0.1:1",
               STL_UPDATE_MIRROR="http://127.0.0.1:1")
    return env


def discover(installed, env, build, mode, *, current=True):
    command = [installed / "runtime/node.exe", installed / "mcp-server/dist/index.js"]
    with subprocess.Popen(command, cwd=installed, env=dict(env, STELLARIS_AI_TOOL_MODE=mode),
                          stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL,
                          text=True, encoding="utf-8") as child:
        # Only our isolated child is owned by this script.
        timer = Timer(25, child.kill)
        timer.start()
        try:
            def send(request):
                child.stdin.write(json.dumps({"jsonrpc":"2.0", **request}) + "\n")
                child.stdin.flush()
            send({"method":"initialize","id":1,"params":{"protocolVersion":"2025-03-26",
                  "clientInfo":{"name":"launcher-payload","version":"1"},"capabilities":{}}})
            initial = json.loads(child.stdout.readline())["result"]
            info = initial["serverInfo"]
            check(info["name"] == PLUGIN and info["version"].endswith(build), info)
            send({"method":"notifications/initialized"})
            start = perf_counter()
            send({"method":"tools/list","id":2,"params":{}})
            listing = child.stdout.readline().rstrip("\r\n")
            discovery_ms = round((perf_counter()-start)*1000, 2)
            tools = [t["name"] for t in json.loads(listing)["result"]["tools"]]
            child.stdin.close()
            check(child.wait(timeout=10) == 0 and len(set(tools)) == len(tools), mode)
            check(tools and all(isinstance(t, str) and t for t in tools), mode)
            if current:
                check("ai_player_host_session" in tools and "ai_player_wait_for_update" in tools,
                      f"{mode} missing unified session entry")
            return {"version":info["version"], "count":len(tools), "tools":sorted(tools),
                    "instructions_bytes":len(initial.get("instructions", "").encode("utf-8")),
                    "tools_list_wire_bytes":len(listing.encode("utf-8")), "tools_list_elapsed_ms":discovery_ms}
        finally:
            timer.cancel()
            if child.poll() is None:
                child.kill()


def validate(root, files, build, previous_zip, setup):
    env = environment(root)
    plugins = root / "plugins"
    installed = plugins / PLUGIN
    launcher = LAUNCHER / "stl.exe"
    check("STL_PLUGINS_DIR" in (LAUNCHER / "docs/SITE.md").read_text("utf8"), "no documented plugin isolation")
    check(b"STL_PLUGINS_DIR" in launcher.read_bytes(), "launcher lacks isolation")

    def execute(*args):
        return subprocess.run(args, cwd=root, env=env, stdin=subprocess.DEVNULL, timeout=110,
                              capture_output=True, encoding="mbcs" if args[0] == setup else "utf8", errors="replace",
                              creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))

    def run(*args):
        result = execute(*args)
        check(result.returncode == 0, (result.stdout + result.stderr)[-1500:])
        return result.stdout.strip()

    version = run(launcher, "--version")
    check(version.startswith("stl "), version)
    marker = "isolation-" + root.name
    sentinel = plugins / marker
    sentinel.mkdir()
    (sentinel / "stl-plugin.json").write_text(json.dumps({**json.loads(files["stl-plugin.json"]),
                                                           "id":marker, "name":marker}), encoding="utf-8")
    # A fresh, random marker must be the sole visible plugin before any mutation.
    listed = run(launcher, "plugins").splitlines()
    check(len(listed) == 1 and listed[0].split()[0] == marker, "isolation unconfirmed")

    current = root / "unpacked" / PLUGIN
    prior = root / "prior" / PLUGIN
    if previous_zip:
        with ZipFile(previous_zip) as z:
            for entry in z.infolist():
                path = P(entry.filename)
                check(path.parts[:1] == (PLUGIN,) and ".." not in path.parts and ":" not in entry.filename
                      and (prior.parent/path).resolve().is_relative_to(prior), entry.filename)
            z.extractall(prior.parent)
        previous = {x.relative_to(prior).as_posix():x.read_bytes() for x in filelist(prior)}
        check(json.loads(previous["stl-plugin.json"])["id"] == PLUGIN, "wrong previous plugin")

    retries = []

    def install(source, expected=None):
        check(source.resolve() in (current, prior) and (source / "stl-plugin.json").is_file(), source)
        check(installed.resolve().parent == plugins and plugins.resolve().parent == root, "unexpected target")
        proc = execute(launcher, "plugin", "install", source)
        if proc.returncode and expected is not None and "a file in it is in use" in proc.stderr and "nothing was changed" in proc.stderr:
            # Windows can briefly retain an image handle after Node has exited.
            # Retry once, only after proving the previous installation is intact.
            verify(expected)
            retries.append(source.parent.name)
            proc = execute(launcher, "plugin", "install", source)
        check(proc.returncode == 0, (proc.stdout + proc.stderr)[-1500:])
        msg = proc.stdout.strip()
        check(str(installed).casefold() in msg.casefold(), msg)
        return msg.splitlines()[0].split(" (")[0].split(" into ")[0]

    def verify(mapping):
        actual = {p.relative_to(installed).as_posix() for p in filelist(installed)
                  if p.relative_to(installed).parts[0] not in ("config", "logs")}
        check(actual == mapping.keys(), list(actual ^ mapping.keys())[:6])
        for path, data in mapping.items():
            check((installed / path).read_bytes() == data, path)
        check((installed / "config/stellaris_ai_player.ini").read_bytes() == settings, "settings differ")
        check((installed / "logs/retained.txt").read_bytes() == b"preserved", "logs differ")

    actions = [install(root / "unpacked" / PLUGIN)]
    settings = files["defaults/stellaris_ai_player.ini"]
    (installed / "logs").mkdir(exist_ok=True)
    (installed / "logs/retained.txt").write_bytes(b"preserved")
    verify(files)
    run(launcher,"plugin","remove",PLUGIN)
    check(not installed.exists() and sentinel.is_dir(),"clean uninstall failed")
    actions.append(install(prior if previous_zip else current))
    settings_path = installed / "config/stellaris_ai_player.ini"
    settings = settings_path.read_bytes() + b"\r\n; isolated upgrade check\r\n"
    settings_path.write_bytes(settings)
    (installed / "logs").mkdir(exist_ok=True)
    (installed / "logs/retained.txt").write_bytes(b"preserved")
    actions.append(install(current, previous if previous_zip else files))
    verify(files)
    node = installed / "runtime/node.exe"
    exported = run(node, "--input-type=module", "--eval",
                   'const mod=await import(new URL("../P0.mjs",process.argv[1]));console.log(typeof mod.runP0)',
                   (installed / "mcp-server/dist/p0.js").as_uri())
    check(exported == "function", "missing runP0 export")
    mcp = {mode:discover(installed, env, build, mode) for mode in ("compact", "full")}
    profile = root / "dsh/profiles/desktop"
    profile.mkdir(parents=True)
    (profile / "package.json").write_text("{}", "utf8")
    patch = profile / "cordis.patch.yml"
    patch.write_text("- id: mcp-stellaris-ai-player\n", "utf8")
    bundle = installed / "logs/DSH-registration"
    run(node, installed / "Host-DSH.mjs")
    check(not bundle.exists(), "duplicate registration")
    patch.write_text("[]\n", "utf8")
    run(node, installed / "Host-DSH.mjs")
    row = read(bundle / "cordis.patch.yml")[0]["insert"][0]
    check(row["name"] == "@deepseek-ai/dsh-mcp-manager/server"
          and row["config"] == dict(serverName=PLUGIN, transport="stdio", command=str(node),
                                    args=[str(installed / "mcp-server/dist/index.js")])
          and patch.read_text("utf8") == "[]\n", "invalid DSH connection")
    runtime = run(node, "--version")
    if previous_zip:
        actions.append(install(prior, files))
        verify(previous)
        # Exercise the bundled installer and its own backups in the same marked
        # sandbox. Check the path printed by a non-mutating call before upgrade.
        listing = run(setup, "--list-backups")
        check(root.name in listing and str(installed.relative_to(root)) in listing, "setup isolation unconfirmed")
        run(setup, "--upgrade", "--launcher", LAUNCHER)
        verify(files)
        run(setup, "--check", "--launcher", LAUNCHER)
        backups = re.findall(r"--restore ([a-f0-9]{32})\b", run(setup, "--list-backups"))
        check(len(backups) == 1, "expected one Setup restore point")
        run(setup, "--restore", backups[0], "--launcher", LAUNCHER)
        verify(previous)
    check(installed.resolve() == plugins / PLUGIN, "unsafe remove")
    run(launcher, "plugin", "remove", PLUGIN)
    check(not installed.exists() and sentinel.is_dir(), "isolated uninstall did not complete")
    return dict(launcher=version, local_folder_operations=actions, fresh_config=True,
                roundtrip=bool(previous_zip), isolated_remove=True, retained=["config", "logs"],
                runtime=runtime, mcp=mcp, runP0_import_verified=True, registration_bundle_prepared=True,
                transient_locks_retried=retries, setup_upgrade_restore=bool(previous_zip),
                duplicate_row_guard=True, live_dsh_registered=False, game_loaded=False, exchange_connected=False)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--source-only", action="store_true", help="export production sources without binaries")
    mode.add_argument("--validate-isolated", action="store_true", help="also run the internal isolated upgrade suite")
    parser.add_argument("--node-root", type=P, help="Windows Node.js x64 folder with node.exe and LICENSE")
    parser.add_argument("--previous", type=P, help="Previous Launcher.zip for --validate-isolated")
    args = parser.parse_args()
    if args.previous and not args.validate_isolated:
        parser.error("--previous requires --validate-isolated")
    version.check()
    manifest = read(ROOT / "plugin/stl-plugin.template.json")
    build = read(ROOT / "version.json")["build"]
    check(manifest["schema"] == 2 and manifest["id"] == PLUGIN and manifest["dll"] == DLL and
          manifest["game"]["exe_timestamps"] == [version.sdk_timestamp()] and
          re.fullmatch(r"M5\.6-p0-\d{8}\.\d+", build), "unexpected plugin manifest")
    dest = ROOT / "build" / build.removeprefix("M5.6-") / "deploy"
    check(dest.resolve() == dest, "deployment directory must be local")
    dest.mkdir(exist_ok=True, parents=True)
    root = P(tempfile.mkdtemp(prefix="run-", dir=dest)).resolve()
    print(root, flush=True)
    sources = source_archive(root)
    if args.source_only:
        print(root / "source.zip", sources)
        return
    files, count = collect(manifest, build, args.node_root)
    output = archive(root, files, build)
    result = dict(build_id=build, plugin=manifest["version"], package=output.name, bytes=output.stat().st_size,
                  production_dependencies=count, files=len(files), archive_checked_by_bytes=True)
    result["source"] = sources
    result["standalone"] = standalone(root, output, files, build)
    with tempfile.TemporaryDirectory(dir=root) as tmp:
        env = environment(P(tmp))
        result["discovery"] = {mode: discover(root / "unpacked" / PLUGIN, env, build, mode)
                               for mode in ("compact", "full")}
    result["isolated_validation_requested"] = args.validate_isolated
    if args.validate_isolated:
        result.update(validate(root, files, build, args.previous, root / result["standalone"]["installer"]))
        result["standalone"]["executed"] = bool(args.previous)
    (root / "launcher-validation.json").write_text(json.dumps(result, ensure_ascii=False, indent=2)+"\n", "utf8")
    print(output, result["standalone"]["installer"], "source.zip")


if __name__ == "__main__":
    main()
