"""Exercise trusted local release artifacts in disposable Windows plugin trees.

The default CI route needs neither a launcher, a DSH profile, an old binary,
nor network access. Pass --launcher-dir to test stl install/remove and repeat
--previous for historical Launcher.zip files. No game or desktop is started.
"""
import argparse
import configparser
import hashlib
import json
import os
from pathlib import Path
import re
import stat
import subprocess
import sys
import tempfile
from zipfile import ZipFile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "m56/unified"))
import build

check = build.check
PLUGIN = build.PLUGIN
INI = "config/stellaris_ai_player.ini"


def digest(data):
    return hashlib.sha256(data).hexdigest()


def missing_module(files, name, verify):
    # Negative control on a throwaway mapping. Never change the archive, the
    # installed modules or the production runtime for a regression test.
    broken = files.copy()
    del broken[name]
    try:
        verify(broken)
    except ValueError as error:
        check("missing module:" in str(error) and Path(name).stem+".js" in str(error),
              "omission rejected for an unrelated reason")
    else:
        raise ValueError("module omission went undetected")
    verify(files)
    return name


def inventory(path, *, plugin):
    result = {}
    names = set()
    with ZipFile(path) as archive:
        entries = archive.infolist()
        check(0 < len(entries) <= 40000 and sum(e.file_size for e in entries) <= 1024**3, "archive bounds")
        for entry in entries:
            name = entry.filename
            check(not entry.is_dir() and not stat.S_ISLNK(entry.external_attr >> 16)
                  and entry.file_size <= 256*1024**2 and name == entry.orig_filename
                  and not re.search(r'[\x00-\x1f\\:*?"<>|]', name), "invalid archive entry")
            check(all(part and part.strip() == part and not part.endswith(".") and not re.fullmatch(
                r"(?i)(?:con|prn|aux|nul|com[0-9]|lpt[0-9])(?:\..*)?", part)
                for part in name.split("/")), "unsafe archive name")
            check(name.casefold() not in names, "duplicate archive member")
            names.add(name.casefold())
            check(Path(name).suffix.lower() not in {".sav", ".pfx", ".pem", ".log", ".jsonl", ".pdb", ".obj"},
                  "unexpected private file")
            if plugin:
                check(name.startswith(PLUGIN+"/"), "wrong plugin folder")
                name = name[len(PLUGIN)+1:]
                check(name.split("/")[0].lower() not in {"config", "logs", "m56-run.json"}, "bundled user data")
            result[name] = archive.read(entry)
    return result


class Payload:
    def __init__(self, path):
        self.path = Path(path).resolve(strict=True)
        self.sha256 = digest(self.path.read_bytes())
        files = inventory(self.path, plugin=True)
        manifest = json.loads(files["stl-plugin.json"])
        meta = json.loads(files["unified.json"])
        self.version = manifest["version"]
        self.build = meta["build_id"]
        check(manifest["id"] == PLUGIN and manifest["dll"] == build.DLL
              and meta["protocol_version"] == 1 and meta["dll_bytes"] == len(files[build.DLL])
              and re.fullmatch(r"M5\.6-p0-\d{8}\.\d+", self.build), "plugin identity")
        for key in (build.DLL, build.EXCHANGE, "runtime/node.exe"):
            build.check_binary(files[key], key)
        for key in ("runtime/LICENSE", "mcp-server/dist/index.js", "mcp-server/P0.mjs",
                    build.DEFAULT_INI, "3-Pair.cmd", "4-Run.cmd", "Host-DSH.mjs"):
            check(files[key], "missing runtime input "+key)
        check(self.build.encode() in files["mcp-server/dist/protocol.js"] and
              self.build.encode("utf-16le") in files[build.EXCHANGE] and
              self.build.encode() in files[build.DLL], "mixed binary builds")
        self.negative = missing_module(files, "mcp-server/dist/pipe-client.js", build.verify_module_closure)
        ini = configparser.ConfigParser(interpolation=None)
        ini.read_string(files[build.DEFAULT_INI].decode("utf-8-sig"))
        check(ini["player"]["mode"] == "auto" and not ini.getboolean("mcp", "manage_dsh_registration"),
              "unexpected DSH or role default")
        check(all(b"pair --unified "+role in files["3-Pair.cmd"] for role in (b"Host", b"Peer"))
              and b"run --unified" in files["4-Run.cmd"], "incomplete role entry points")
        self.hashes = {key:digest(value) for key,value in files.items()}

    def identity(self):
        return dict(version=self.version, build=self.build, launcher_sha256=self.sha256, files=len(self.hashes),
                    detected_omission=self.negative)

    def verify(self, path):
        actual = {p.relative_to(path).as_posix():digest(p.read_bytes()) for p in build.filelist(path)
                  if p.relative_to(path).parts[0] not in {"config", "logs"}}
        check(actual == self.hashes, "installed payload differs from "+self.version)


def source_identity(source_zip, current):
    files = inventory(source_zip, plugin=False)
    negative = missing_module(files, "mcp-server/src/pipe-client.ts", build.source_closure)
    version = json.loads(files["version.json"])
    check(version["version"] == current.version and version["build"] == current.build, "source version")
    check(all(name in files for name in json.loads(files["maintenance/tests.json"])), "missing public test")
    check(not any(set(Path(p).parts) & {"node_modules", "dist", "build", ".git", ".local"} for p in files),
          "generated file present in source")
    sources = {"mcp-server/dist/"+p[len("mcp-server/src/"):-3]+".js" for p in files
               if p.startswith("mcp-server/src/") and p.endswith(".ts") and not p.endswith(".d.ts")}
    check(sources == {p for p in current.hashes if p.startswith("mcp-server/dist/")}, "source/dist module mismatch")
    control_available = tuple(map(int, current.version.split("."))) >= (1, 8, 0)
    hosts = set(build.HOST_MODULES)
    if control_available:
        hosts.update(("Host-Control.mjs", "Host-Control.cmd"))
    else:
        hosts.discard("Host-Control.mjs")
    for key in ("LICENSE", *sorted(hosts), build.DEFAULT_INI, "stl-plugin.json",
                "mcp-server/P0.mjs", "mcp-server/protocol.json", "mcp-server/package.json",
                "mcp-server/package-lock.json"):
        name = "m56/unified/"+key if key in hosts else key
        if key == "stl-plugin.json":
            name = "plugin/stl-plugin.template.json"
        elif key == build.DEFAULT_INI:
            name = "plugin/"+key
        check(name in files, "source missing "+key)
        expected = files[name]
        if key.endswith(".cmd"):
            # build.collect() always distributes batch files as CRLF, even
            # when the source archive was exported from an LF checkout.
            expected = expected.replace(b"\r\n", b"\n").replace(b"\n", b"\r\n")
        check(digest(expected) == current.hashes.get(key), "source and payload differ at "+key)
    if control_available:
        for key in ("maintenance/installer_matrix.py", "mcp-server/src/continuity.ts",
                    "mcp-server/src/order-book.ts", "docs/stellaris-ai-player/SKILL.md"):
            check(key in files, "Source.zip missing "+key)
    return dict(files=len(files), modules=len(sources), sha256=digest(source_zip.read_bytes()),
                detected_omission=negative)


class Sandbox:
    def __init__(self, root, installer, current, launcher):
        self.root = root
        self.env = build.environment(root)
        self.plugins = root / "plugins"
        self.target = self.plugins / PLUGIN
        self.launcher = launcher
        self.setup = installer
        self.current = current
        self.steps = []
        self.cursor = self.target/"logs/local-m56/consumer.json"
        self.orders = self.target/"logs/local-m56/order-batches/batches.jsonl"
        self.profile = root/"dsh/profiles/desktop"
        self.settings = self.marker = self.cursor_bytes = self.order_bytes = None
        check(root.resolve() == root and not self.target.exists() and
              self.env["STL_PLUGINS_DIR"] == str(self.plugins) and
              self.env["LOCALAPPDATA"] == str(root/"local") and self.env["DSH_HOME"] == str(root/"dsh"),
              "isolated environment required")
        # Check the exact randomized suffix before invoking any installer write.
        suffix = str(self.target.relative_to(root.parent)).encode("ascii")
        check(suffix in self.invoke(self.setup, "--list-backups"), "Setup did not select the isolated target")
        self.sentinel = self.plugins / ("isolation-"+root.name)
        self.sentinel.mkdir()
        with ZipFile(current.path) as z:
            manifest = json.loads(z.read(PLUGIN+"/stl-plugin.json"))
        manifest.update(id=self.sentinel.name, name=self.sentinel.name)
        (self.sentinel/"stl-plugin.json").write_text(json.dumps(manifest), encoding="utf8")
        if launcher:
            self.stl = launcher/"stl.exe"
            check("STL_PLUGINS_DIR" in (launcher/"docs/SITE.md").read_text("utf8") and
                  b"STL_PLUGINS_DIR" in self.stl.read_bytes(), "unsupported stl isolation")
            self.launcher_version = self.invoke(self.stl, "--version").decode().strip()
            check(self.launcher_version.startswith("stl "), "launcher version")
            self.marker_only()

    def invoke(self, *args, failure=None):
        check(self.target.resolve() == self.target and self.plugins.resolve().parent == self.root and
              self.env["STL_PLUGINS_DIR"] == str(self.plugins), "redirected plugin target")
        proc = subprocess.run(args, env=self.env, cwd=self.root, timeout=120, stdin=subprocess.DEVNULL,
                              capture_output=True, creationflags=subprocess.CREATE_NO_WINDOW)
        if failure is None:
            if proc.returncode:
                # Setup keeps the Windows console code page when redirected.
                encoding = "mbcs" if args[0] == self.setup else "utf8"
                detail = proc.stderr.decode(encoding, "replace").strip()[-800:]
                detail = detail.replace(str(self.root), "<sandbox>").replace(str(Path.home()), "<home>")
                raise ValueError(f"{Path(args[0]).name} failed, exit {proc.returncode}: {detail}")
        else:
            check(proc.returncode == 1 and failure in proc.stderr, "unexpected rejection")
        return proc.stdout

    def marker_only(self):
        rows = self.invoke(self.stl, "plugins").splitlines()
        check(len(rows) == 1 and rows[0].split()[0] == self.sentinel.name.encode(), "stl isolation unconfirmed")

    def command(self, *args):
        return self.invoke(self.setup, *args, "--launcher", self.launcher or self.root)

    def mark(self, revision):
        # Different revisions before upgrade and restore detect accidental
        # restoration of stale local data. This is a retention fixture only.
        self.settings = (self.target/INI).read_bytes()+f"\r\n; installer matrix {revision}\r\n".encode()
        (self.target/INI).write_bytes(self.settings)
        self.marker = f"retained revision {revision}".encode()
        logs = self.target/"logs"
        logs.mkdir(exist_ok=True)
        (logs/"retained.txt").write_bytes(self.marker)
        # A valid inert cursor and dispatch reference exercise the actual
        # Continuity and OrderBook paths. Neither grants control.
        scope = dict(session_id="sp-test", player_id="observer-test", country_id=17, generation="1")
        pair = dict(since_revision=revision, event_cursor=revision*5)
        checkpoint = dict(consumer="00000000-0000-4000-8000-000000000001", scope=scope,
                          streams={"L0":{"base":pair}}, strategy=False)
        order = dict(actor=dict(session=scope["session_id"], player=scope["player_id"], country=17, generation="1"),
                     batch_id="install-check", operation_id=f"test-{revision}", method="set_research",
                     intent={}, when=revision)
        self.cursor_bytes = json.dumps(checkpoint).encode()
        self.order_bytes = (json.dumps(order)+"\n").encode()
        self.orders.parent.mkdir(parents=True, exist_ok=True)
        self.cursor.write_bytes(self.cursor_bytes)
        self.orders.write_bytes(self.order_bytes)

    def retained(self):
        check((self.target/INI).read_bytes() == self.settings, "settings rolled back or lost")
        check((self.target/"logs/retained.txt").read_bytes() == self.marker, "logs rolled back or lost")
        check(self.cursor.read_bytes() == self.cursor_bytes, "event cursor changed")
        check(self.orders.read_bytes() == self.order_bytes, "order reference changed")

    def readback(self, payload):
        # Run the installed readers in a separate process. Older distributions
        # predate OrderBook but must still preserve its data across a rollback.
        dist = self.target/"mcp-server/dist"
        has_book = "mcp-server/dist/order-book.js" in payload.hashes
        result = json.loads(self.invoke(self.target/"runtime/node.exe", "--input-type=module", "--eval", """
            const {Continuity} = await import(process.argv[1]);
            const reader = new Continuity();
            const {actor,operation_id} = JSON.parse(process.argv[2]);
            const pair = reader.soloPair(actor.session, actor.player);
            let order;
            if (process.argv[3]) {
                const {OrderBook} = await import(process.argv[3]);
                order = new OrderBook(reader.orderDirectory).find(actor, operation_id);
            }
            console.log(JSON.stringify({pair,order}));
        """, (dist/"continuity.js").as_uri(), self.order_bytes.decode().strip(),
            (dist/"order-book.js").as_uri() if has_book else ""))
        check(result.get("pair") == json.loads(self.cursor_bytes)["streams"]["L0"]["base"],
              "installed reader cannot resume event cursor")
        if has_book:
            check(result.get("order") == json.loads(self.order_bytes), "installed reader cannot find order")
        return ["event_cursor", "order_reference"] if has_book else ["event_cursor"]

    def verify(self, stage, payload):
        payload.verify(self.target)
        if payload == self.current:
            self.command("--check")
        self.retained()
        counts = {}
        for mode in ("compact", "full"):
            listing = build.discover(self.target, self.env, payload.build, mode)
            counts[mode] = listing["count"]
        readable = self.readback(payload)
        self.retained()
        check(self.sentinel.is_dir() and not (self.plugins/".sap-pending").exists(), "incomplete installation")
        self.steps.append(dict(stage=stage, build=payload.build, mcp_tools=counts,
                               files=len(payload.hashes), cursor_sha256=digest(self.cursor_bytes),
                               orders_sha256=digest(self.order_bytes), config_sha256=digest(self.settings),
                               readable=readable, retained=["config", "logs", "event_cursor", "order_reference"]))

    def roles(self):
        check(not self.profile.exists() and not (self.root/"local/Programs/DeepSeek Harness").exists(),
              "Peer requires an empty DSH profile")
        # Both unified entry points validate identity and the actual installed
        # binaries before the game-owner check. Stop there, before pairing,
        # private ticket lookup, a network connection or any DSH process.
        for role in ("Peer", "Host"):
            self.invoke(self.target/build.EXCHANGE, "run", "--unified", role, "--parent", "0",
                        failure=b"Exchange: owner_pid_required")
        self.invoke(self.target/build.EXCHANGE, "run", "--unified", "Other", "--parent", "0",
                    failure=b"Exchange: role_required")
        check(not self.profile.exists() and not (self.target/"m56-run.json").exists(), "unexpected role activation")
        self.profile.mkdir(parents=True)
        package, patch = self.profile/"package.json", self.profile/"cordis.patch.yml"
        package.write_bytes(b"{}")
        patch.write_bytes(b"[]\n")
        node = self.target/"runtime/node.exe"
        exported = self.invoke(node, "--input-type=module", "--eval",
                               'console.log(typeof (await import(process.argv[1])).runP0)',
                               (self.target/"mcp-server/P0.mjs").as_uri())
        check(exported.strip() == b"function", "paired MCP module did not load")
        self.invoke(node, self.target/"Host-DSH.mjs", "--prepare")
        bundle = build.read(self.target/"logs/DSH-registration/cordis.patch.yml")
        row = bundle[0]["insert"][0]
        check(row["name"] == "@deepseek-ai/dsh-mcp-manager/server" and
              row["config"] == dict(serverName=PLUGIN, transport="stdio", command=str(node),
                                    args=[str(self.target/"mcp-server/dist/index.js")]), "Host stdio registration")
        check(package.read_bytes() == b"{}" and patch.read_bytes() == b"[]\n", "profile mutation")
        self.retained()

    def cycle(self, previous):
        original = previous or self.current
        if previous:
            check(digest(previous.path.read_bytes()) == previous.sha256, "changed prior archive")
            base = self.root/"prior" if self.launcher else self.plugins
            with ZipFile(previous.path) as archive:
                archive.extractall(base)
            previous.verify(base / PLUGIN)
            if self.launcher:
                self.invoke(self.stl, "plugin", "install", base/PLUGIN)
            else:
                (self.target/INI).parent.mkdir()
                (self.target/INI).write_bytes((self.target/build.DEFAULT_INI).read_bytes())
        else:
            self.command()
        check((self.target/INI).read_bytes() == (self.target/build.DEFAULT_INI).read_bytes(), "default config")
        self.mark(1)
        self.verify("previous" if previous else "fresh", original)
        self.command("--upgrade")
        self.verify("upgrade", self.current)
        self.roles()
        backups = re.findall(rb"--restore ([a-f0-9]{32})\b", self.command("--list-backups"))
        check(len(backups) == 1, "expected one rollback point")
        self.mark(2)
        self.command("--restore", backups[0].decode())
        self.verify("restore", original)
        self.mark(3)
        self.command("--upgrade")
        self.verify("reupgrade", self.current)
        result = dict(origin=original.identity(), seed=("stl" if self.launcher else "archive") if previous else "Setup",
                      current=self.current.identity(), steps=self.steps, peer_without_dsh="validated_to_owner_check",
                      host_profile="isolated_bundle_verified", runP0_import_verified=True,
                      game_started=False, live_dsh=False)
        if self.launcher:
            self.invoke(self.stl, "plugin", "remove", PLUGIN)
            self.marker_only()
            check(not self.target.exists() and self.sentinel.is_dir(), "isolated uninstall")
            result.update(stl=self.launcher_version, uninstall="stl_remove_verified")
        else:
            result["uninstall"] = "requires_local_stl"
        return result


def run_matrix(launcher_zip, setup, source_zip, *, previous=(), work_dir=None, launcher_dir=None):
    """Return JSON-compatible observations. Any failed check raises immediately."""
    check(os.name == "nt", "Windows x64 required for installer validation")
    current = Payload(launcher_zip)
    setup = Path(setup).resolve(strict=True)
    source = source_identity(Path(source_zip).resolve(strict=True), current)
    installer = setup.read_bytes()
    build.check_binary(installer, "Setup")
    check(current.path.read_bytes() in installer, "Setup and Launcher.zip differ")
    setup_hash = digest(installer)
    del installer
    launcher = Path(launcher_dir).resolve(strict=True) if launcher_dir else None
    parent = Path(work_dir or tempfile.gettempdir()).resolve(strict=True)
    origins = [Payload(path) for path in previous]
    check(len({p.sha256 for p in origins}) == len(origins), "duplicate previous archive")
    runs = []
    for old in [None, *origins]:
        with tempfile.TemporaryDirectory(dir=parent, prefix="d1-") as folder:
            root = Path(folder)
            check(root.resolve() == root and root.parent == parent and not root.is_junction(), "isolation root")
            check(digest(setup.read_bytes()) == setup_hash, "Setup changed")
            runs.append(Sandbox(root, setup, current, launcher).cycle(old))
    return dict(build=current.build, version=current.version, setup_sha256=setup_hash, source=source, runs=runs)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for arg in ("launcher-zip", "setup", "source-zip"):
        parser.add_argument("--"+arg, type=Path, required=True)
    parser.add_argument("--previous", type=Path, action="append", default=[])
    parser.add_argument("--work-dir", type=Path)
    parser.add_argument("--launcher-dir", type=Path)
    parser.add_argument("--output", type=Path)
    args = vars(parser.parse_args())
    output = args.pop("output")
    encoded = json.dumps(run_matrix(**args), indent=2)+"\n"
    if output:
        output.write_text(encoded, encoding="utf8")
    print(encoded, end="")


if __name__ == "__main__":
    main()
