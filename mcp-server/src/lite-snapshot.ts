import { isDeepStrictEqual } from "node:util";
import { PipeError, type PipeClient } from "./pipe-client.js";
import { multiplayer, singleplayer, type Response } from "./protocol.js";

export type SnapshotScope = {
  session_id: string;
  player_id: string;
  country_id: number;
  session_generation: string;
  empire_name?: string;
  founder_species?: unknown;
};

type Row = Record<string, unknown>;
type Summary = Row & { complete: boolean };
type Catalog = "resources" | "fleets" | "colonies";
const reads = [
  "get_session", "get_research_control_state", "get_status", "get_economy", "get_fleets",
  "get_colonies", "get_construction_control_state", "get_research_control_state",
  "get_control_state", "get_species", "get_session"
] as const;
const catalogs = new Map<string, Catalog>([
  ["get_economy", "resources"], ["get_fleets", "fleets"], ["get_colonies", "colonies"]
]);
const uint = (x: unknown): x is number => typeof x === "number" && Number.isSafeInteger(x) && x >= 0;
const text = (x: unknown): x is string => typeof x === "string" && !!x.trim();
const row = (x: unknown): x is Row => !!x && typeof x === "object" && !Array.isArray(x);
function requireData(ok: unknown, source: string): asserts ok {
  if (!ok) throw new PipeError("snapshot_incomplete", "Incomplete readback: " + source);
}
function list(x: unknown, source: string): Row[] {
  requireData(Array.isArray(x) && x.every(row), source);
  return x;
}
function fields(data: Row, ...keys: string[]): Row {
  const result: Row = {};
  for (const key of keys) {
    const v = data[key];
    if (typeof v === "string") result[key] = v.slice(0, 96);
    else if (v === null || typeof v === "number" || typeof v === "boolean") result[key] = v;
  }
  return result;
}
function changed(): never {
  throw new PipeError("session_changed", "The game, observation or authorized civilization changed during readback.");
}
function checkSignal(signal: AbortSignal) {
  if (signal.aborted) throw new PipeError("cancelled", "Snapshot readback cancelled.");
}

// A live scan is not an atomic DLL snapshot. Only advance after validating a
// complete page. Keep the pre-scan cursor so updates during the scan can drain.
export class LiteSnapshot {
  private readonly scope: SnapshotScope;
  private stage = 0;
  private offset = 0;
  private limit = 100;
  private total?: number;
  private fleetRevision?: number;
  private readonly counts = { resources: 0, fleets: 0, colonies: 0, native_fleet_orders: 0 };
  private readonly warnings = new Set<string>();
  private readonly orders = new Map<string, Row>();
  private readonly terminal: Row[] = [];
  private terminalCount = 0;
  private readonly summary: Row = {};
  private fence?: { cursor:number;revision:number };
  private failed?: PipeError;

  constructor(scope: SnapshotScope) {
    if (!text(scope.session_id) || !text(scope.player_id) || !uint(scope.country_id) ||
        !text(scope.session_generation) || !/^[1-9]\d*$/u.test(scope.session_generation)) changed();
    this.scope = structuredClone(scope);
  }

  private identity(reply: Response) {
    const s = this.scope, d = reply.data;
    const generation = d.session_generation;
    if (reply.session_id !== s.session_id || reply.player_id !== s.player_id ||
        reply.country_id !== s.country_id || ("country_id" in d && d.country_id !== s.country_id) ||
        !(text(generation) || uint(generation)) || String(generation) !== s.session_generation) changed();
  }

  private fingerprint(data: Row, name: boolean, species: boolean) {
    if (name) {
      if (!text(data.empire_name) || (this.scope.empire_name !== undefined &&
          this.scope.empire_name !== data.empire_name)) changed();
      this.scope.empire_name = data.empire_name;
    }
    if (species) {
      const f = data.founder_species;
      if (f !== null && (!row(f) || !uint(f.species_id))) changed();
      if (this.scope.founder_species !== undefined && !isDeepStrictEqual(this.scope.founder_species, f)) changed();
      this.scope.founder_species = structuredClone(f);
      if (f === null) this.warnings.add("founder_species_unavailable");
    }
  }

  private receipts(domain: "fleet" | "construction", rows: unknown, terminal = false, planet?: unknown) {
    for (const order of list(rows, domain + " orders")) {
      if ("country_id" in order && order.country_id !== this.scope.country_id) changed();
      requireData(uint(order.order_id) && text(order.status), domain + " order identity/status");
      const id = domain + "/" + order.order_id;
      const item: Row = { domain, ...fields(order, "order_id", "status", "action", "construction_type",
        "fleet_id", "planet_id", "target_system_id", "starbase_id", "construction_target_id") };
      if (uint(planet)) item.planet_id = planet;
      if (terminal) {
        this.orders.delete(id);
        this.terminalCount++;
        this.terminal.push(item);
        if (this.terminal.length > 6) this.terminal.shift();
      } else this.orders.set(id, item);
    }
  }

  private catalog(key: Catalog, d: Row) {
    const page = key === "fleets" ? d : d.page;
    requireData(row(page) && page.offset === this.offset, key + " page offset");
    const next = page.next_offset;
    requireData(next === null || (uint(next) && next > this.offset && next <= 0x100000), key + " next_offset");
    const batch = list(d[key], key);
    requireData(batch.length <= this.limit, key + " page size");
    if (key !== "fleets") {
      requireData(uint(page.total_entries) && page.total_entries >= this.offset + batch.length && (next === null ?
        page.total_entries <= this.offset + this.limit :
        next >= this.offset + batch.length && next <= this.offset + this.limit && next < page.total_entries),
        key + " page bounds");
      if (this.total !== undefined && this.total !== page.total_entries) this.warnings.add(key + "_registry_changed");
      this.total = page.total_entries;
    }
    if (key === "resources" && d.resource_rows_complete === false)
      this.warnings.add("resource_rows_incomplete");
    if (key === "colonies") {
      requireData(d.colonies_readable === true, "colony registry");
      if (Array.isArray(d.target_diagnostics) && d.target_diagnostics.length) this.warnings.add("unresolved_colony_references");
    } else if (key === "fleets") {
      if (this.fleetRevision !== undefined && this.fleetRevision !== d.fleet_revision) this.warnings.add("fleet_revision_changed");
      if (uint(d.fleet_revision)) this.fleetRevision = d.fleet_revision;
      for (const fleet of batch) {
        if ("country_id" in fleet && fleet.country_id !== this.scope.country_id) changed();
        this.receipts("fleet", fleet.dsh_orders);
        if (fleet.orders_readable === false) this.warnings.add("native_queue_unreadable");
        if (uint(fleet.native_order_count)) this.counts.native_fleet_orders += fleet.native_order_count;
      }
      // The DLL repeats empire-wide receipts on every fleet page, including
      // landed missions without a fleet. Read the last copy and dedupe by id.
      if (next === null) {
        this.receipts("fleet", d.colonization_orders);
        this.receipts("fleet", d.colony_ship_orders);
        this.receipts("fleet", d.terminal_orders, true);
      }
    }
    this.counts[key] += batch.length;
    if (next !== null) {
      this.offset = next;
      return false;
    }
    if (this.total !== undefined && this.counts[key] !== this.total) this.warnings.add(key + "_unresolved_entries");
    return true;
  }

  private record(method: typeof reads[number], reply: Response) {
    const d = reply.data;
    const key = catalogs.get(method);
    if (key) return this.catalog(key, d);
    // get_session and get_research_control_state both expose updates.Cursor().
    // Bracket the whole scan, including the control and species tail. The
    // mark is a read fence only, never the consumer's acknowledgement.
    if ((method === "get_session" || method === "get_research_control_state") && uint(d.event_cursor)) {
      if (this.fence && (d.event_cursor < this.fence.cursor || reply.revision < this.fence.revision)) changed();
      if (!this.fence) {
        this.summary.cursor_start = d.event_cursor;
        this.summary.revision_start = reply.revision;
      }
      this.fence = { cursor:d.event_cursor, revision:reply.revision };
      this.summary.cursor_end = d.event_cursor;
      this.summary.revision_end = reply.revision;
    }
    if (method === "get_session") {
      if (!singleplayer(reply) || d.is_human_controlled === true) changed();
      if ("civilization_fingerprint" in d) {
        const f = d.civilization_fingerprint;
        if (!row(f) || ("bound" in f && f.bound !== true) ||
            ("country_id" in f && f.country_id !== this.scope.country_id) ||
            ("session_id" in f && f.session_id !== this.scope.session_id) ||
            ("session_generation" in f && f.session_generation !== this.scope.session_generation)) changed();
        this.fingerprint(f, true, true);
      }
    } else if (method === "get_species") this.fingerprint(d, false, true);
    else if (method === "get_status") {
      this.summary.status = fields(d, "capital_colony_id", "population_raw", "empire_size_raw", "country_type");
    } else if (method === "get_construction_control_state") {
      requireData(d.colonies_readable === true && text(d.mode), "construction control");
      const planets = list(d.planets, "construction planets");
      for (const p of planets) {
        for (const k of ["pending", "active_orders", "unconfirmed_orders"]) this.receipts("construction", p[k], false, p.planet_id);
        this.receipts("construction", p.terminal_orders, true, p.planet_id);
      }
      this.summary.construction = { mode: d.mode, planets: planets.length,
        held: planets.filter(p => p.mode === "manual_hold").length };
    } else if (method === "get_research_control_state") {
      requireData(row(d.areas) && uint(d.event_cursor), "research control");
      const areas: Row = {};
      for (const key of ["physics", "society", "engineering"]) {
        const a = d.areas[key];
        requireData(row(a) && text(a.control_mode), "research " + key);
        areas[key] = fields(a, "control_mode", "current_tech_key", "pending_tech_key", "action_state", "submission_state");
      }
      this.summary.research = areas;
    } else if (method === "get_control_state") {
      if (d.bound !== true) changed();
      this.fingerprint(d, true, false);
      requireData(text(d.mode) && Array.isArray(d.managed_actions) && d.managed_actions.every(text), "empire control");
      this.summary.control = { ...fields(d, "mode", "active_fleet_count", "object_overrides", "research_hold",
        "construction_hold", "exploration_hold", "expansion_hold", "colonization_hold", "colonizer_build_hold", "special_expansion_hold", "military", "ship_construction", "diplomacy"),
        managed_actions: d.managed_actions.slice(0, 14).map(s => s.slice(0, 80)) };
    }
    return true;
  }

  async step(client: Pick<PipeClient, "request">, signal: AbortSignal, deadline: number): Promise<Summary> {
    checkSignal(signal);
    if (this.failed) throw this.failed;
    while (this.stage < reads.length) {
      const method = reads[this.stage];
      const partial = { complete: false, next_read: method, offset: this.offset, counts: { ...this.counts } };
      if (performance.now() >= deadline) return partial;
      const paged = catalogs.has(method);
      const parameters = paged ? { offset: this.offset, limit: this.limit } :
        method === "get_species" ? { offset: 0, limit: 1 } : {};
      try {
        const reply = await client.request(method, { signal, deadline, sessionId: this.scope.session_id,
          playerId: this.scope.player_id, parameters, changesState: false });
        checkSignal(signal);
        if (multiplayer(reply)) throw new PipeError("multiplayer_unsupported", "Multiplayer readback is disabled.");
        // Pipe server size errors are unscoped. Retry only the same read,
        // never the previous page and never any game command.
        if (reply.status === "error" && reply.data.message === "Response exceeds the pipe limit; use a smaller page") {
          requireData(paged && this.limit > 1, method + " exceeds the DLL frame limit");
          this.limit = Math.max(1, Math.floor(this.limit / 2));
          continue;
        }
        if (reply.status !== "ok") throw new PipeError(reply.status, method + ": " + reply.status);
        this.identity(reply);
        if (this.record(method, reply)) {
          this.stage++;
          this.offset = 0;
          this.total = undefined;
          this.limit = reads[this.stage] === "get_fleets" ? 32 : 100;
        }
      } catch (err) {
        checkSignal(signal);
        if (err instanceof PipeError && err.status === "request_timeout") return partial;
        const failure = err instanceof PipeError ? err : new PipeError("invalid_pipe_response", "Invalid " + method + " readback.");
        if (["session_changed", "game_not_loaded", "not_bound", "multiplayer_unsupported",
          "snapshot_incomplete", "invalid_pipe_response"].includes(failure.status)) this.failed = failure;
        throw failure;
      }
    }
    return { complete: true, scan: "live_paginated", atomic:false, ...this.summary, counts: { ...this.counts },
      orders: { active_count: this.orders.size, active: [...this.orders.values()].slice(0, 12),
        terminal_count: this.terminalCount, terminal: [...this.terminal],
        truncated: this.orders.size > 12 || this.terminalCount > this.terminal.length },
      warnings: [...this.warnings] };
  }
}
