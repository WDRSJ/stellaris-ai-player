import { isDeepStrictEqual } from "node:util";

type Row = Record<string, unknown>;
const row = (value: unknown): value is Row =>
  !!value && typeof value === "object" && !Array.isArray(value);
const names = (list: string) => new Set(list.trim().split(/\s+/));

// Only project supported reads. A new method, a mutation and a failed read
// must keep their native evidence even if the caller requested a small view.
const reads = names(`
  get_status get_session get_identity get_control_state get_changes
  get_events get_pending_events get_event_details get_research get_research_control_state
  get_economy get_colonies get_planets get_planet_build_options get_construction_control_state
  get_government get_leaders get_species get_traditions get_situations
  get_diplomacy get_diplomatic_offers get_diplomatic_actions get_wars get_war_options get_claim
  get_fleets get_military_action get_military_ship_build_options get_colony_ship_build_options
  get_ship_designs get_ship_design_options get_armies get_army_recruit_options get_invasion_options
  get_star_systems get_galaxy get_expansion get_colonization_options get_special_expansion_options
`);

// Keep the original names of identifiers, eligibility, prices and sources.
// Do not walk arbitrary maps (resource keys, effects, MOD fields), executable
// arguments, continuation objects or quoted receipts looking for aliases.
const lists = names(`
  candidates queued_items options rows choices contacts actions items ships fleets fragments
  planets colonies systems surveyed_sites designs hulls templates armies
  hired_leaders non_roster_candidates assignment_options edicts policies council_positions
  offers first_contacts situations wars events pending_events exhibits
`);
const orders = names(`
  operations unresolved_operations pending active_orders unconfirmed_orders terminal_orders
  military_ship_orders colonization_orders colony_ship_orders construction_queue
`);

function mapped(value: unknown, project: (item: Row) => Row): unknown {
  if (!Array.isArray(value)) return value;
  return value.map(item => row(item) ? project(item) : item);
}

function alias(out: Row, aliasKey: string, ...sources: string[]): void {
  if (!Object.hasOwn(out, aliasKey)) return;
  if (sources.some(key => Object.hasOwn(out, key) && isDeepStrictEqual(out[key], out[aliasKey])))
    delete out[aliasKey];
}

// Both the order and last_readback often contain the same native receipt.
// Name the fields shared by these two observations, retaining every differing
// value at its own location (e.g. accepted vs. charged vs. delivered).
function order(item: Row): Row {
  const readback = item.last_readback;
  if (!row(readback) || Object.hasOwn(readback, "same_as_order")) return item;
  const same: string[] = [];
  const distinct: [string, unknown][] = [];
  for (const [key, value] of Object.entries(readback)) {
    if (key !== "last_readback" && Object.hasOwn(item, key) && isDeepStrictEqual(item[key], value))
      same.push(key);
    else distinct.push([key, value]);
  }
  if (!same.length) return item;
  const compact = {same_as_order: same, ...Object.fromEntries(distinct)};
  return JSON.stringify(compact).length < JSON.stringify(readback).length
    ? {...item, last_readback: compact} : item;
}

function card(item: Row): Row {
  const out = {...item};
  alias(out, "internal_key", "key", "construction_key", "tech_key");
  alias(out, "localized_name", "display_name", "name");
  alias(out, "display_name", "name");
  alias(out, "localized_description", "description");
  alias(out, "resource_cost", "effective_cost");
  alias(out, "unavailable_reason", "reason");
  alias(out, "currently_available_state", "availability_state");
  if (row(out.current)) out.current = card(out.current);
  for (const key of Object.keys(out)) {
    if (lists.has(key)) out[key] = mapped(out[key], card);
    if (orders.has(key)) out[key] = mapped(out[key], order);
  }
  return out;
}

function project(data: Row): Row {
  const out = card(data);
  if (row(data.areas))
    out.areas = Object.fromEntries(Object.entries(data.areas).map(([area, entry]) =>
      [area, row(entry) ? card(entry) : entry]));
  if (row(data.operation)) {
    // P0 get_control_state returns two aliases of one native receipt. Only
    // remove the singular copy when the original records agree in full.
    // Page links and explicit references to a singular path remain valid.
    const id = data.operation.operation_id;
    const singularPath = [data.hint, row(data.detail) ? data.detail.hint : null, data.operation.hint]
      .some(value => typeof value === "string" && /\boperation(?:\.|\[|\/)/.test(value));
    if (!singularPath && typeof id === "string" && id.length &&
        (data.operation_id === undefined || data.operation_id === id) &&
        (data.operation_count === undefined || data.operation_count === 1) &&
        Array.isArray(data.operations) && data.operations.length === 1 &&
        isDeepStrictEqual(data.operation, data.operations[0])) delete out.operation;
    else out.operation = order(data.operation);
  }
  if (row(data.action_capabilities))
    out.action_capabilities = Object.fromEntries(Object.entries(data.action_capabilities).map(([name, info]) =>
      [name, row(info) ? card(info) : info]));
  if (row(data.control_readback)) out.control_readback = project(data.control_readback);
  if (Array.isArray(data.replies)) out.replies = mapped(data.replies, reply => {
    if (reply.status !== "ok" || typeof reply.method !== "string" || !reads.has(reply.method)) return reply;
    return row(reply.data) ? {...reply, data: project(reply.data)} : project(reply);
  });
  return out;
}

// Projection is independent of wire packing. Full/brief clients still use
// their existing response paths, and the caller can address object fields
// before encoding lists. No query, write, paging or cursor side effects.
export function decisionView<T extends {status:string; data:Row}>(
  method: string, reply: T, params: Row = {},
): T {
  const d = reply.data;
  if (reply.status !== "ok" || !reads.has(method) || !row(d) || d.response_incomplete ||
      d.resync_required || d.history_gap || d.requires_confirmation ||
      params.view === "full" || params.view === "brief") return reply;
  const data = project(d);
  const outer: Row = reply;
  for (const key of ["country_id","game_date","session_id","player_id"]) {
    if (outer[key] != null && outer[key] === data[key]) delete data[key];
  }
  // Keep the clock state and the player's pause reason. Detailed timing
  // diagnostics matter when progress is suspect, not on each healthy read.
  if (d.game_clock_available === true && d.game_clock_stalled === false &&
      (d.game_clock_status === "running" || d.game_clock_status === "paused")) {
    delete data.last_day_advance;
    delete data.last_day_advance_days;
    delete data.game_clock_available;
    delete data.game_clock_stalled;
    if (d.is_paused === false && d.pause_source === "unknown") delete data.pause_source;
  }
  return {...reply, data};
}
