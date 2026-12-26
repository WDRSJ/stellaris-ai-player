"""Check or update release metadata. Native addresses and ABI checks are never rewritten."""
import argparse
from datetime import date, datetime
import json
from pathlib import Path
import re
import tempfile


ROOT = Path(__file__).resolve().parents[1]
META = "version.json"
TRIPLE = r"(?:0|[1-9][0-9]*)(?:\.(?:0|[1-9][0-9]*)){2}"
BUILD = r"M5\.6-p0-([0-9]{8})\.([1-9][0-9]*)"
PE = r"0x[0-9A-Fa-f]{8}"


def validate(v):
    if not isinstance(v, dict) or set(v) != {"version", "build", "game"}:
        raise ValueError(f"{META} requires version, build and game")
    for key, pattern in (("version", TRIPLE), ("game", TRIPLE), ("build", BUILD)):
        if not isinstance(v[key], str) or not re.fullmatch(pattern, v[key]):
            raise ValueError(f"Invalid {key}: {v[key]!r}")
    datetime.strptime(re.fullmatch(BUILD, v["build"])[1], "%Y%m%d")
    return v


def read_version():
    return validate(json.loads((ROOT / META).read_text(encoding="utf-8-sig")))


def sdk_timestamp():
    # The launcher and the wire profile identify the reviewed SDK, never a
    # random executable found on a maintainer's machine during a build.
    sdk = (ROOT / "bridge/include/sdk/stellaris_sdk.hpp").read_text(encoding="utf-8")
    values = re.findall(rf"(?m)^\s*inline constexpr uint32_t kExeTimestamp\s*=\s*({PE});", sdk)
    if len(values) != 1:
        raise ValueError("Expected a single PE timestamp in the SDK")
    return "0x" + values[0][2:].upper()


def asset_prefix(v):
    return f"Stellaris-AI-Player-v{v['version']}-Stellaris-{v['game']}"


def rules(v):
    version, build, game = v["version"], v["build"], v["game"]
    stamp = sdk_timestamp()
    profile = game + "-" + stamp[2:]
    profile_literal = rf'"{TRIPLE}-[0-9A-Fa-f]{{8}}"'
    # Restrict each edit to an existing field. Fail before writing if the
    # expected source shape changed. Leave historical versions in prose alone.
    yield "plugin/stl-plugin.template.json", [
        (rf'"version": "{TRIPLE}"', f'"version": "{version}"'),
        (rf' Build {BUILD}"', f' Build {build}"'),
        (rf'"exe_timestamps": \["{PE}"\]', f'"exe_timestamps": ["{stamp}"]'),
    ]
    yield "bridge/include/core/operations.hpp", [(rf'Build\[\]="{BUILD}"', f'Build[]="{build}"')]
    yield "bridge/include/core/peer_compatibility.hpp", [
        (rf'kPluginVersion = "{TRIPLE}"', f'kPluginVersion = "{version}"')]
    yield "bridge/include/core/game_profile.hpp", [
        (rf'kProfile\[\]\s*=\s*{profile_literal}', f'kProfile[] = "{profile}"'),
        (rf'kTimestampText\[\]\s*=\s*"{PE}"', f'kTimestampText[] = "{stamp}"'),
    ]
    yield "mcp-server/P0.mjs", [(rf'const build="{BUILD}"', f'const build="{build}"')]
    yield "mcp-server/src/protocol.ts", [(rf'const buildId="{BUILD}"', f'const buildId="{build}"')]
    yield "mcp-server/src/p0.ts", [(rf'action\.profile==={profile_literal}', f'action.profile==="{profile}"')]
    yield "m56/exchange/Exchange.cs", [
        (rf'const string Build = "{BUILD}"', f'const string Build = "{build}"'),
        (rf'Equals\(o\["profile"\],{profile_literal}\)', f'Equals(o["profile"],"{profile}")'),
    ]
    yield "m56/exchange/TestExchange.cs", [
        (rf'profile={profile_literal}', f'profile="{profile}"'),
    ]
    yield "m56/package/现场操作单.md", [
        (rf"^# 单人测试与交还 · {TRIPLE}", f"# 单人测试与交还 · {version}"),
        (rf"^# {BUILD} 双人隔离验收单 · {TRIPLE}", f"# {build} 双人隔离验收单 · {version}"),
    ]
    yield "m56/unified/BUILD.md", [
        (rf"Stellaris {TRIPLE} 的 PE 时间戳 {PE}", f"Stellaris {game} 的 PE 时间戳 {stamp}"),
    ]
    prefix = rf"Stellaris-AI-Player-v{TRIPLE}-Stellaris-{TRIPLE}"
    yield "m56/unified/README.zh-CN.md", [
        (rf"^# Stellaris AI Player {TRIPLE} · {BUILD}", f"# Stellaris AI Player {version} · {build}"),
        (rf"Stellaris {TRIPLE}（PE 时间戳 `{PE}`）", f"Stellaris {game}（PE 时间戳 `{stamp}`）"),
        (rf"(?:{BUILD}|{prefix})-Setup\.exe", asset_prefix(v) + "-Setup.exe", None),
        (rf"{prefix}-Launcher\.zip", asset_prefix(v) + "-Launcher.zip", None),
    ]
    for language in ("zh-CN", "en"):
        fields = [
            (rf"Stellaris AI Player {TRIPLE}", f"Stellaris AI Player {version}"),
            (rf"Stellaris {TRIPLE}", f"Stellaris {game}"),
            (BUILD, build),
        ]
        check_version = (rf"{TRIPLE}(?= 的构建号)" if language == "zh-CN" else rf"(?<=for version ){TRIPLE}", version)
        yield f"docs/Player-Guide.{language}.html", [*fields, check_version,
            (rf"STELLARIS AI PLAYER　 /　 {TRIPLE}", f"STELLARIS AI PLAYER　 /　 {version}", None),
            (rf"{prefix}-Setup\.exe", asset_prefix(v) + "-Setup.exe", None),
        ]
        if language == "zh-CN":
            yield "docs/MCP-Quickstart.md", [*fields,check_version]
        else:
            yield "docs/MCP-Quickstart-EN.md", fields
    # Optional developer guide, absent from production-only exports.
    if (ROOT / "m56/exchange/README.md").is_file():
        yield "m56/exchange/README.md", [(rf"^# {BUILD} 双端证据采集源码", f"# {build} 双端证据采集源码")]


def plan(v):
    changes = {}
    for name, fields in rules(validate(v)):
        path = ROOT / name
        if path.resolve() != path:
            raise ValueError(f"Unexpected redirected path: {name}")
        original = path.read_bytes()
        source = original.decode("utf-8")
        for pattern, replacement, *limit in fields:
            source, count = re.subn(pattern, lambda _: replacement, source, flags=re.MULTILINE)
            expected = limit[0] if limit else 1
            if not count or (expected is not None and count != expected):
                raise ValueError(f"{name}: {count} matches for {pattern!r}. Review version.py")
        updated = source.encode("utf-8")
        if original != updated:
            changes[path] = (original, updated)
    return changes


def check():
    v = read_version()
    diff = plan(v)
    if diff:
        names = ", ".join(str(p.relative_to(ROOT)) for p in diff)
        raise ValueError(f"Metadata mismatch: {names}. Review version.json then run python maintenance/version.py sync")
    return v


def replace(path, before, after):
    tmp = tempfile.NamedTemporaryFile(dir=path.parent, suffix=".tmp", delete=False)
    pending = Path(tmp.name)
    try:
        with tmp:
            tmp.write(after)
        if path.read_bytes() != before:
            raise ValueError(f"File changed during sync: {path}")
        pending.replace(path)
    finally:
        pending.unlink(missing_ok=True)


def update(v, original):
    changes = plan(v)
    # Commit version.json last. Even after an interruption, sync can recover
    # all derived fields using the surviving metadata file.
    if v != validate(json.loads(original.decode("utf-8-sig"))):
        changes[ROOT / META] = (original, (json.dumps(v, indent=2) + "\n").encode())
    written = []
    try:
        for path, (before, after) in changes.items():
            replace(path, before, after)
            written.append(path)
        return check()
    except BaseException:
        for path in reversed(written):
            before, after = changes[path]
            try:
                replace(path, after, before)
            except (ValueError, OSError) as err:
                print(f"Review {path} before sync: {err}")
        raise


def next_build(current):
    day, seq = re.fullmatch(BUILD, current).groups()
    today = date.today().strftime("%Y%m%d")
    return f"M5.6-p0-{max(day, today)}.{int(seq) + 1 if day >= today else 1}"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="command")
    sub.add_parser("check", help="Read-only check (default)")
    sub.add_parser("sync", help="Refresh checked-in fields from version.json and the SDK")
    change = sub.add_parser("set", help="Prepare a new version without publishing")
    change.add_argument("--version", required=True)
    change.add_argument("--build", help="Default: next dated build number")
    change.add_argument("--game", help="Stellaris target after reviewing native compatibility")
    args = parser.parse_args()
    try:
        if args.command in ("set", "sync"):
            original = (ROOT / META).read_bytes()
            v = validate(json.loads(original.decode("utf-8-sig")))
            if args.command == "set":
                new = dict(version=args.version, game=args.game or v["game"])
                changed = any(new[k] != v[k] for k in new)
                new["build"] = args.build or (next_build(v["build"]) if changed else v["build"])
                if changed and new["build"] == v["build"]:
                    raise ValueError("A different release target requires a distinct build ID")
                v = validate(new)
            value = update(v, original)
        else:
            value = check()
        print(json.dumps(value))
    except (OSError, ValueError) as err:
        parser.error(str(err))


if __name__ == "__main__":
    main()
