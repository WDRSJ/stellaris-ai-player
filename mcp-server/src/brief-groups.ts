import { z } from "zod";

type Row = Record<string, unknown>;
const names = (list: string) => new Set(list.trim().split(/\s+/));
const label = z.string().min(1).max(256);
export const includeSchema = z.union([label, z.array(label).min(1).max(32)]).describe(
  "Decision groups or exact top-level keys, including MOD fields. summary, economy, market, research, planets, construction, expansion, military, society, government, leaders, diplomacy, events, orders, control. Omit for all."
);

// Group whole objects, with their native IDs, conditions, quotes and action
// arguments intact. Include selects a subset of this page, never a new read.
const marketTerms = names(`currency_key currency_stockpile_raw currency_storage settlement_currency
  market_view market_fee_by_side_percent is_galactic_market max_multiplier monthly_budget_observer trade_found`);
const market = new Set([...marketTerms, "monthly_trades"]);
const groups = new Map<string, Set<string>>([
  ["summary", names("summary overview workforce_summary stats shortages")],
  ["market", market],
  ["economy", new Set([...market, ...names(`economy resources shortages monthly_population empire_size
    empire_size_raw population population_raw starbase_capacity naval_capacity naval_capacity_used owned_colony_count`)])],
  ["research", names("research areas idle_areas research_slots pending_research research_hold exact_filter")],
  ["planets", names(`planets colonies workforce_summary population monthly_population enslaved_population
    construction expansion parallel_slots zone_slots free_jobs construction_queue target_diagnostics`)],
  ["construction", names(`construction construction_queue construction_type zone_slots free_jobs
    construction_hold buildable_only include_built include_queued queue_length queue_status`)],
  ["expansion", names("expansion exploration_hold expansion_hold special_expansion_hold colonization_hold colonizer_build_hold")],
  ["military", names(`military fleets fleet_assignments armies ship_roster designs ship_construction
    army_combat army_recruitment army_transport naval_capacity naval_capacity_used starbase_capacity
    military_ship_orders colony_ship_orders colonization_orders terminal_orders wars`)],
  ["society", names(`society leaders hired_leaders non_roster_candidates recruitment assignment_options
    trait_options traditions tradition_kind definition_keys ascension_slots tradition_quote government
    authority civics ethics government_type origin ruler council_positions current_agenda agenda_key
    agenda_progress edicts policies`)],
  ["government", names(`government authority civics ethics government_type origin ruler
    council_positions current_agenda agenda_key agenda_progress edicts policies`)],
  ["leaders", names(`leaders hired_leaders non_roster_candidates assignment_options trait_options recruitment
    recruitment_pool_available autopick_leader_traits hired leader_found`)],
  ["diplomacy", names(`diplomacy contacts first_contacts agenda war_query wars offers pre_ftl_observation_only
    known_empires intel`)],
  ["events", names(`attention pending_events events situation_log situations alerts notifications
    attention_links sources unmapped_alert_families event_resolution review_method`)],
  ["orders", names(`orders construction construction_queue operations unresolved_operations pending
    active_orders unconfirmed_orders terminal_orders military_ship_orders colony_ship_orders
    colonization_orders design_reconciliation queue_length queue_status queued_items`)],
  ["control", names(`control control_readback control_domains action_capabilities managed_actions
    native_actions inapplicable_actions unsupported_actions object_overrides full_strategy
    civilization_fingerprint context empire_name empire_type display_name`)],
]);

// A single-domain page is the whole decision, including any MOD-specific
// fields. Exact key requests can still pick a smaller part of that page.
const domains = new Map<string, Set<string>>([
  ["economy", names("get_economy")],
  ["research", names("get_research get_research_control_state")],
  ["planets", names("get_planets get_colonies get_planet_build_options get_construction_control_state get_colonization_options")],
  ["construction", names("get_planet_build_options get_construction_control_state")],
  ["expansion", names("get_star_systems get_galaxy get_expansion get_colonization_options get_special_expansion_options")],
  ["military", names(`get_fleets get_armies get_military_action get_ship_designs get_ship_design_options
    get_military_ship_build_options get_colony_ship_build_options get_army_recruit_options get_invasion_options
    get_wars get_war_options get_claim`)],
  ["society", names("get_government get_leaders get_species get_traditions")],
  ["government", names("get_government")],
  ["leaders", names("get_leaders")],
  ["diplomacy", names("get_diplomacy get_diplomatic_actions get_diplomatic_offers get_wars get_war_options get_claim")],
  ["events", names("get_pending_events get_event_details get_events get_changes get_situations")],
  ["orders", names("get_construction_control_state get_research_control_state")],
]);
const statusSummary = names(`economy research idle_areas construction military diplomacy contacts leaders
  expansion society situation_log orders outliner empire_size_raw population_raw attention sources`);
// An exact list is still a decision page. Keep its governing conditions
// (e.g. the edict fund or trading fee) even when no other list is requested.
const conditions = new Map<string, Set<string>>([
  ["get_status", names("empty_means speed pause_attribution unmapped_alert_families local_gui_read")],
  ["get_government", names("summary current_agenda agenda_key agenda_progress active_only available_only")],
  ["get_traditions", names("summary tradition_kind ascension_slots definition_found native_detail_requested")],
  ["get_planets", names("native_adapter disabled period queue_length parallel_slots population monthly_population enslaved_population")],
  ["get_economy", marketTerms],
  ["get_leaders", names("autopick_leader_traits hired leader_found")],
  ["get_diplomatic_actions", names(`pre_ftl_observation_only acceptance acceptance_mode auto_accepted
    terms_paged effect_requires_separate_observation empire_applicable`)],
  ["get_planet_build_options", names(`construction_type queue_status queue_length free_jobs buildable_only
    include_queued include_built catalog_hint slot_page source_removable previous_district_key`)],
]);
const context = names(`
  level scope mode section status result_scope revision state_revision country_type carrier_type brief delta
  window_scope atomic mixed_samples values_as_of_hours in_game is_paused game_hours game_speed game_date game_turn_at_preflight
  is_multiplayer mp_supported is_human_controlled bound native_ai_suppressed lifecycle_state
  control control_readback full_strategy inspected_action p0 paired_read unacknowledged_pair stop_requested control_version release_readback
  writes_allowed granted_methods managed_actions control_domains goal_next requires_confirmation reason message hint
  error readback_required resync_required response_incomplete history_gap history_gaps response_retry follow_up
  action can_submit can_build availability availability_state selectable disabled requirements
  native_explanation native_adapter cost quote price fee effective_cost_raw resource_deficit
  observed_event_cursor watch deadline wake_reason events pending_events attention_links
  event_token event_kind event_resolution_active requires_resolution native_deadline_game_hour
  selection_available choices_unverified subject_kind primary_routing scope_unverified
  operation operations unresolved_operations operation_phase operation_confirmed submitted do_not_retry
  offset limit page total_entries offset_scope available choice_eligibility coverage
  unreadable_targets unreadable_sources sparse_page page_reread exact_filter content
`);
const prefix = /^(?:next_|resume_|has_more|more_|game_clock_|pause_|session_|p0_|source_|scan_|permission_|grant_|requires_|cost_|charge_|refund_|price_|quoted_)/;
const suffix = /_(?:id|ids|cursor|revision|offset|page|next|lookup|limit|scope|count|scale|unit|reason|readable|available|valid|allowed|supported|complete|truncated|confirmed|verified|quote|cost|price|fee)$/;
function required(method: string, key: string): boolean {
  return context.has(key) || prefix.test(key) || suffix.test(key) || conditions.get(method)?.has(key) === true;
}

function matches(method: string, data: Row, group: string, key: string): boolean {
  if (group === key || groups.get(group)?.has(key)) return true;
  if (group === "operation" && key === "operations" && Array.isArray(data.operations) && data.operations.length === 1)
    return true;
  if (group === "summary" && method === "get_status" && statusSummary.has(key)) return true;
  if (method === "get_status" && group === "attention" && key === "sources" && Array.isArray(data.attention)) return true;
  if (method === "get_planet_build_options" && group === "options" && key === "zone_slots" &&
      (data.slot_page === true || data.requires_slot_filter === true) && Array.isArray(data.options)) return true;
  if (method === "get_leaders" && group === "non_roster_candidates" && key === "recruitment" &&
      Array.isArray(data.non_roster_candidates)) return true;
  return false;
}

function wholeDecision(method: string, data: Row, group: string): boolean {
  if (domains.get(group)?.has(method)) return true;
  if (method === "get_planets" && data.section === group) return true;
  // The native market query returns the view name (e.g. "monthly" or
  // "history"). Ordinary economy breakdowns may also have a rows array.
  if (method === "get_economy" && group === "market" && typeof data.market_view === "string") return true;
  // An event's identity, pending dialog, deadline and permissions are peers
  // of its options, not properties of the individual option. Keep them together.
  if (method === "get_event_details" && group === "options" && Array.isArray(data.options)) return true;
  return method === "get_pending_events" && group === "pending_events" && Array.isArray(data.pending_events);
}

export function includeFields(method: string, data: Row, include: z.infer<typeof includeSchema>): Row {
  const wanted = [...new Set(Array.isArray(include) ? include : [include])];
  const found = new Set(wanted.filter(group => wholeDecision(method, data, group)));
  const whole = found.size > 0;
  if (whole && found.size === wanted.length) return data;
  const entries = Object.entries(data).filter(([,value]) => value !== undefined);
  const uncertain = data.history_gap || data.resync_required || data.response_incomplete || data.requires_confirmation;
  // Paired L1 uses separate samples rather than SP digest fields. Keep each
  // sample's own revision, page and error alongside its values (p0.ts).
  const samples = method === "get_status" && data.samples && typeof data.samples === "object" && !Array.isArray(data.samples)
    ? Object.entries(data.samples) : [];
  const selectedSamples = samples.filter(([name]) => {
    let selected = false;
    for (const group of wanted) {
      if (group !== "summary" && group !== "samples" && group !== name &&
          !(name === "get_economy" && group === "economy") &&
          !(name === "get_research" && group === "research") &&
          !(name === "get_wars" && ["military", "diplomacy", "wars"].includes(group))) continue;
      found.add(group);
      selected = true;
    }
    return selected || whole || uncertain;
  });
  const kept = entries.filter(([key]) => {
    if (key === "samples" && selectedSamples.length) return true;
    let selected = false;
    for (const group of wanted) {
      if (!matches(method, data, group, key)) continue;
      found.add(group);
      selected = true;
    }
    return selected || whole || required(method, key) || uncertain;
  });
  const unmatched = wanted.filter(group => !found.has(group));
  if (!unmatched.length && kept.length === entries.length && selectedSamples.length === samples.length)
    return data;
  const projected = Object.fromEntries(kept);
  if (selectedSamples.length) projected.samples = Object.fromEntries(selectedSamples);
  return {...projected, projection: {
    include: wanted,
    omitted_count: entries.length - kept.length,
    ...(selectedSamples.length < samples.length ? {omitted_sample_count:samples.length-selectedSamples.length} : {}),
    ...(unmatched.length ? {unmatched, available: [...entries.map(([key]) => key).filter(key => !required(method, key)),
      ...samples.map(([name])=>name)]} : {}),
    ...(Object.hasOwn(data, "projection") ? {source: data.projection} : {}),
  }};
}
