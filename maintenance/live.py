"""Probe an installed bridge in an already running game. No world, save or control changes."""
import argparse
import json
from pathlib import Path
import subprocess


# Use the shipped read transport directly, without opening or resuming the
# desktop's continuity ledger. Never request player binding or a writer lease.
PROBE = r"""
import {PipeClient} from "./mcp-server/dist/pipe-client.js";
import {readSettings} from "./mcp-server/dist/config.js";
import {buildId} from "./mcp-server/dist/protocol.js";
const client = new PipeClient(readSettings());
const signal = new AbortController().signal;
const report = {build: buildId, scope: "session_and_first_roster_page"};
try {
  if (buildId !== process.argv[2]) throw Error("mcp_version_mismatch");
  const session = await client.request("get_session", {signal, changesState:false});
  if (session.status !== "ok") throw Error(session.status);
  if (session.data.build_id !== buildId) throw Error("game_version_mismatch");
  const generation = session.data.session_generation;
  const multiplayer = session.data.is_multiplayer;
  if (!session.session_id || !generation || typeof multiplayer !== "boolean")
    throw Error("session_identity_missing");
  const roster = await client.request("list_empires", {signal, changesState:false,
    sessionId:session.session_id, parameters:{offset:0, limit:100}});
  if (roster.status !== "ok") throw Error(roster.status);
  const data = roster.data;
  if (roster.session_id !== session.session_id || data.session_generation !== generation ||
      data.build_id !== buildId) throw Error("session_changed");
  if (!data.available || !Array.isArray(data.empires) || data.offset !== 0)
    throw Error("roster_unavailable");
  console.log(JSON.stringify({...report,status:"ok", multiplayer, date:session.game_date,
    roster_page_size:data.empires.length, more:data.next_offset!=null}));
} catch(e) {
  const reason = e.status || e.message;
  process.exitCode = ["game_not_running", "game_not_loaded", "pipe_not_available", "temporarily_disconnected"].includes(reason) ? 2 : 1;
  console.log(JSON.stringify({...report, status:"not_verified", reason}));
} finally {
  client.close();
}
"""


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    default = Path.home() / "Documents/Paradox Interactive/Stellaris/plugins/stellaris-ai-player"
    parser.add_argument("--plugin", type=Path, default=default, help="directory containing unified.json")
    plugin = parser.parse_args().plugin.resolve()
    expected = json.loads(Path(__file__).resolve().parents[1].joinpath("version.json").read_text("utf-8-sig"))
    node = plugin / "runtime/node.exe"
    if not node.is_file() or not (plugin / "unified.json").is_file():
        raise SystemExit("Plugin missing. Pass --plugin with the installed directory.")
    installed = json.loads((plugin / "unified.json").read_text("utf-8-sig"))
    if installed.get("build_id") != expected["build"]:
        raise SystemExit("Installed build differs from version.json. No session opened.")
    try:
        return subprocess.run([node, "--input-type=module", "-", expected["build"]], cwd=plugin,
                              input=PROBE, text=True, encoding="utf-8", timeout=75).returncode
    except subprocess.TimeoutExpired:
        raise SystemExit("Read-only probe timed out. No result confirmed.") from None


if __name__ == "__main__":
    raise SystemExit(main())
