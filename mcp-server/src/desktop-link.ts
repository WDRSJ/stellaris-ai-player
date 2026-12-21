import { randomUUID } from "node:crypto";
import { existsSync, lstatSync, mkdirSync, readFileSync, realpathSync, renameSync, unlinkSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { fileURLToPath, pathToFileURL } from "node:url";
import { buildId, type Response } from "./protocol.js";
import { replyProcessId } from "./pipe-client.js";

// Registration is a configuration result. Only an actual initialized stdio
// transport can publish an observation, and a game reply is a separate fact.
// The helper verifies the live parent image independently. No tool payload,
// save, observer ID, pipe request or user profile data is needed here.
export class DesktopLink {
  private readonly id = randomUUID();
  private readonly root = fileURLToPath(new URL("../../", import.meta.url));
  private readonly dir = join(this.root, "logs", "DSH-connections");
  private readonly path = join(this.dir, this.id + ".json");
  private timer?: ReturnType<typeof setInterval>;
  private started = 0;
  private clientIdentifiesDsh = false;
  private probe = false;
  private gamePid: number | null = null;
  private gameRole: "sp" | "host" | null = null;
  private generation: string | null = null;
  private refresh?: (row: object, closed: boolean) => boolean;
  private refreshPending = false;
  private lastReply: number | null = null;
  private pipeOpen = false;

  initialized(client?: string) {
    if (this.timer || process.platform !== "win32") return;
    try {
      const manifest = JSON.parse(readFileSync(join(this.root, "unified.json"), "utf8"));
      if (manifest.build_id !== buildId) return;
      for (const p of [join(this.root, "logs"), this.dir]) {
        if (!existsSync(p)) mkdirSync(p);
        if (!this.directory(p)) return;
      }
      // The manager's short-lived dsh-mcp-probe also initializes an MCP
      // connection. It never establishes the Desktop agent's transport.
      this.probe = typeof client === "string" && /(?:^|\/)dsh-mcp-probe$/iu.test(client);
      this.clientIdentifiesDsh = !this.probe && typeof client === "string" &&
        /^(?:@deepseek-ai\/)?(?:deepseek[ _-]?harness|dsh|dsh-mcp-client)(?:[ /]v?\d.*)?$/iu.test(client);
      this.started = Date.now();
      this.publish();
      this.timer = setInterval(() => this.publish(), 15000);
      this.timer.unref();
      process.once("exit", this.close);
      if (this.clientIdentifiesDsh && process.env.STELLARIS_AI_ISOLATED_GOAL !== "1") {
        const helper = join(this.root, "Host-DSH.mjs");
        if (lstatSync(helper).isFile() && realpathSync(helper).toLowerCase() === helper.toLowerCase()) {
          // Reuse only the installed helper's status writer. No CLI, profile
          // changes, extra polling, or game requests in this path.
          void import(pathToFileURL(helper).href).then(module => {
            this.refresh = module.refreshDesktopStatus;
            if (this.refreshPending) this.publish();
          }).catch(() => {});
        }
      }
    } catch { /* A read-only or source installation must still serve MCP. */ }
  }

  gameReply(reply: Pick<Response,"session_id"|"data">) {
    // The bridge, not a request supplied by the model, publishes the current
    // process identity. The suffix is PlayerContext's world generation.
    // Do not persist the complete session token or infer a world from a PID.
    const observed = replyProcessId(reply);
    const generation = reply.data.session_generation;
    const session = /^(sp-)?[1-9]\d{0,9}-\d{1,20}-(\d{1,20})$/u.exec(reply.session_id ?? "");
    if (!observed || !session || (reply.data.build_id !== undefined && reply.data.build_id !== buildId) ||
        (generation !== undefined && generation !== session[2] &&
          !(Number.isSafeInteger(generation) && String(generation) === session[2]))) {
      this.disconnected();
      return;
    }
    const role = session[1] ? "sp" : "host";
    if (this.pipeOpen && this.gamePid !== observed) this.disconnected();
    this.lastReply = Date.now();
    this.refreshPending = true;
    if (!this.pipeOpen || observed !== this.gamePid || role !== this.gameRole || session[2] !== this.generation) {
      this.gamePid = observed;
      this.gameRole = role;
      this.generation = session[2];
      this.pipeOpen = true;
      this.publish();
    }
  }

  disconnected() {
    if (!this.pipeOpen) return;
    this.pipeOpen = false;
    this.refreshPending = true;
    this.publish();
  }

  private directory(p: string) {
    return lstatSync(p).isDirectory() && realpathSync(p).toLowerCase() === p.toLowerCase();
  }

  private publish(closed = false) {
    if (!this.started) return;
    try {
      if (!this.directory(this.dir)) return;
      const next = this.path + ".tmp";
      const data = { schema: 1, build: buildId, link: this.id, pid: process.pid, parent_pid: process.ppid,
        game_pid:this.gamePid,game_role:this.gameRole,game_generation:this.generation,
        probe:this.probe,isolated_goal:process.env.STELLARIS_AI_ISOLATED_GOAL==="1",
        client_identifies_dsh: this.clientIdentifiesDsh, initialized_ms: this.started, sampled_ms: Date.now(),
        game_reply_ms: this.lastReply, game_pipe_open: this.pipeOpen };
      writeFileSync(next, JSON.stringify(data) + "\n", { flag: "wx" });
      try { renameSync(next, this.path); } catch { unlinkSync(next); return; }
      if (this.refresh && (closed || this.refreshPending)) this.refreshPending = !this.refresh(data, closed);
    } catch { /* Diagnostics must never affect dispatch. */ }
  }

  close = () => {
    if (!this.started) return;
    if (this.refresh) {
      this.pipeOpen = false;
      this.publish(true);
    }
    this.started = 0;
    clearInterval(this.timer);
    this.timer = undefined;
    process.off("exit", this.close);
    try {
      if (this.directory(this.dir) && lstatSync(this.path).isFile() &&
          JSON.parse(readFileSync(this.path, "utf8")).link === this.id) unlinkSync(this.path);
    } catch { /* Unclean exits also expire in the reader. */ }
  };
}
