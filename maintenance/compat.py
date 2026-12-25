"""Read-only ABI/update triage. Never infer support from a matching sample."""
import argparse
import json
from pathlib import Path
import re
import struct
import sys

from version import ROOT, sdk_timestamp

SDK = ROOT / "bridge/include/sdk/stellaris_sdk.hpp"
PICKER = ROOT / "bridge/src/hooks/research_picker.cpp"
LOCAL = ROOT / ".local/compat"


def inventory():
    """Read the same declarations and evidence as the bridge, never a second RVA list."""
    stamp = sdk_timestamp()
    guards = [ROOT / "m51/profile.hpp", ROOT / "m51/observed_build.hpp"]
    for folder in ("bridge/include", "bridge/src"):
        guards.extend(p for p in (ROOT / folder).rglob("*") if p.suffix in (".hpp", ".cpp", ".inc"))
    drift = []
    for p in guards:
        for m in re.finditer(r"\bkExeTimestamp\s*==\s*(0x[\da-fA-F]+)", p.read_text("utf8")):
            if int(m[1], 16) != int(stamp, 16):
                drift.append(p.relative_to(ROOT).as_posix())
    if drift:
        raise ValueError("review incompatible SDK assertions: " + ", ".join(drift))

    sdk = SDK.read_text("utf8")
    points = {}
    for group in ("fn", "site"):
        block = sdk.split("namespace " + group + " {", 1)[1].split("}  // namespace", 1)[0]
        for key, value in re.findall(r"constexpr uintptr_t (\w+) = (0x[\da-fA-F]+);", block):
            points[f"{group}::{key}"] = int(value, 16)
    for name, block in re.findall(r"namespace (\w+) \{[^{}]+?kFactoryRva = (0x[\da-fA-F]+);",
                                  sdk.split("namespace cmd {", 1)[1]):
        if int(block, 16):  # SDK uses zero for unresolved or inline factories.
            points["cmd::" + name] = int(block, 16)
    for name in ("fn::CGameState_OnNewGameStarted", "fn::CGameState_OnSavedGameStarted", "fn::CSession_Update"):
        if name not in points:
            raise ValueError(f"missing SDK lifecycle entry {name}")
    if not any(name.startswith("cmd::") for name in points):
        raise ValueError("SDK command factories not recognized")
    picker = PICKER.read_text("utf8")
    rvas = dict(re.findall(r"constexpr std::uintptr_t (\w+) = (0x\w+);", picker))
    patterns = {name: bytes(int(n.strip(), 0) for n in seq.split(","))
                for name, seq in re.findall(r"std::array<std::uint8_t,\s*\d+> (\w+)\{([^}]+)\};", picker)}
    probes = {}
    for key, name in re.findall(r"MatchesCode\(image\s*\+\s*(\w+),\s*(\w+)\)", picker):
        points["picker::" + name] = int(rvas.get(key, key), 16)
        probes["picker::" + name] = patterns[name]
    if not probes or len(probes) != picker.count("!MatchesCode("):
        raise ValueError("review picker native probe declarations")
    observer = (ROOT / "m51/observer.cpp").read_text("utf8")
    size = int(re.search(r"SizeOfImage\s*!=\s*(\d+)", observer)[1])
    return points, probes, {"timestamp": stamp, "image_size": size}


def steam_exe():
    if sys.platform != "win32":
        raise ValueError("pass --exe with the path to the Windows x64 game")
    import winreg
    with winreg.OpenKey(winreg.HKEY_CURRENT_USER, r"Software\Valve\Steam") as key:
        steam = Path(winreg.QueryValueEx(key, "SteamPath")[0])
    libraries = (steam / "steamapps/libraryfolders.vdf").read_text("utf-8-sig")
    roots = {steam, *(Path(p.replace("\\\\", "\\")) for p in re.findall(r'"path"\s+"([^"]+)"', libraries))}
    games = [p for root in roots if (p := root / "steamapps/common/Stellaris/stellaris.exe").is_file()]
    if len(games) != 1:
        raise ValueError("specify the game with --exe (no unique Steam installation)")
    return games[0]


def inspect(exe, points):
    data = exe.read_bytes()
    if data[:2] != b"MZ":
        raise ValueError("expected a Windows PE image")
    nt, = struct.unpack_from("<I", data, 0x3c)
    sig, cpu, count, stamp, optional = struct.unpack_from("<4sHHI8xH", data, nt)
    if sig != b"PE\0\0" or cpu != 0x8664 or data[nt+24:nt+26] != b"\x0b\x02" or not 0 < count <= 96:
        raise ValueError("expected x64 PE32+")
    size, = struct.unpack_from("<I", data, nt + 24 + 56)
    sections = []
    for i in range(count):
        start = nt + 24 + optional + 40*i
        rva, length, pos, flags = struct.unpack_from("<III12xI", data, start + 12)
        if flags & 0x20000000 and pos + length <= len(data):
            sections.append((rva, length, pos))

    def sample(addr):
        for base, length, pos in sections:
            if base <= addr and addr + 16 <= base + length:
                offset = pos + addr - base
                return data[offset:offset+16].hex()
        return None

    samples = {name: [addr, sample(addr)] for name, addr in points.items()}
    files = {}
    for folder, pattern in (("common", "*.txt"), ("events", "*.txt"), ("dlc", "*.zip"), ("dlc", "*.dlc")):
        for p in sorted((exe.parent / folder).rglob(pattern)):
            if p.is_file() and not p.is_symlink():
                stat = p.stat()
                files[p.relative_to(exe.parent).as_posix()] = [stat.st_size, stat.st_mtime_ns]
    return {"timestamp": f"0x{stamp:08X}", "image_size": size, "samples": samples, "files": files}


def baseline(name):
    if not re.fullmatch(r"[a-zA-Z0-9][a-zA-Z0-9_.-]{0,63}", name):
        raise ValueError("expected a simple baseline name or an existing executable")
    return LOCAL / (name + ".json")


def compare(previous, current, old_exe, exe):
    for key in ("timestamp", "image_size"):
        print(f"{key}: {previous[key]} -> {current[key]}")
    old, new = previous["samples"], current["samples"]
    changed = sorted(k for k in old.keys() | new.keys() if old.get(k) != new.get(k))
    print(f"Changed SDK locations or entry samples: {len(changed)}")
    for name in changed:
        print(" ", name, hex(new[name][0]) if name in new else "removed")
    old, new = previous["files"], current["files"]
    edits = []
    for key in sorted(old.keys() | new.keys()):
        if key not in old or key not in new:
            edits.append(("added" if key in new else "removed", key))
        elif old_exe and key.endswith((".txt", ".dlc")):
            if (old_exe.parent / key).read_bytes() != (exe.parent / key).read_bytes():
                edits.append(("content", key))
        elif old[key] != new[key]:
            edits.append(("metadata", key))
    print(f"Script / DLC changes: {len(edits)} (metadata changes are hints only)")
    for kind, key in edits:
        print(" ", kind, key)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--exe", type=Path, help="path to Stellaris.exe")
    mode.add_argument("--local", action="store_true", help="find Stellaris through Steam")
    parser.add_argument("--snapshot", metavar="NAME", help="create a private, immutable local baseline")
    parser.add_argument("--before", metavar="NAME_OR_EXE", help="compare an earlier snapshot or game")
    args = parser.parse_args()
    points, probes, expected = inventory()
    print(f"SDK {expected['timestamp']}: {len(points)} entry points, {len(probes)} picker probes")
    if not any(vars(args).values()):
        return 0
    exe = args.exe or steam_exe()
    current = inspect(exe, points)
    print(f"PE {current['timestamp']}, SizeOfImage {current['image_size']}, {len(current['files'])} script/DLC entries")
    problems = [key for key in expected if current[key] != expected[key]]
    for key, (rva, code) in current["samples"].items():
        if not code or (key in probes and not code.startswith(probes[key].hex())):
            problems.append(f"{key} @ {hex(rva)}")
    if args.before:
        old_exe = Path(args.before) if Path(args.before).is_file() else None
        previous = inspect(old_exe, points) if old_exe else json.loads(baseline(args.before).read_text("utf8"))
        compare(previous, current, old_exe, exe)
    if args.snapshot:
        path = baseline(args.snapshot)
        path.parent.mkdir(parents=True, exist_ok=True)
        with path.open("x", encoding="utf8") as output:
            json.dump(current, output, separators=(",", ":"))
        print("Saved private local baseline", path.name)
    if problems:
        print("Needs review:", ", ".join(problems))
    print("Offline triage only. No offsets, capabilities or launcher settings were changed.")
    return int(bool(problems))


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (ValueError, OSError, struct.error, KeyError, IndexError, TypeError) as error:
        sys.exit(f"compat: {error}")
