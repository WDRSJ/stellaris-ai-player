import { pairedMandate } from "./lite-instructions.js";
import {randomUUID} from "node:crypto";
import type { McpServer } from "@modelcontextprotocol/sdk/server/mcp.js";
import type { CallToolResult } from "@modelcontextprotocol/sdk/types.js";
import { z } from "zod";

import { modelLayer } from "./model-layer.js";
import { l2Input, readL2 } from "./l2.js";
import { bounded, briefRead, cleanText, frontMatter, pageReply, resultScope, READ_BUDGET } from "./response-page.js";
import type { Settings } from "./config.js";
import type { WaitInput } from "./continuity.js";
import {responseView} from "./decision-text.js";
import {waitWatch,continueObservation} from "./wait-watch.js";
import { LiteRuntime } from "./lite.js";
import { PipeClient, PipeError, WritePreflightError } from "./pipe-client.js";
import { buildId, multiplayer, objectId, playerId, revision, sessionId } from "./protocol.js";
import { P0, p0Input, p0Invalid, p0Reads } from "./p0.js";
import { additionalStages, stageChanges } from "./design-input.js";
import { bilateralTrade, federationDraft, proxyAttackers, subjectAgreement } from "./diplomacy-input.js";
import { playerTools, type PlayerReadContext } from "./player-tools.js";
import { actions as playerActions, automationOptions } from "./player-actions.js";
import { agreementActions, federationActions, draftError, designEditError, directAttackFieldsValid, fleetGroupFieldsValid, homeBaseFieldsValid, mergeFieldsValid, upgradeFieldsValid, missionMethods } from "./p0-business.js";
import type { Response } from "./protocol.js";
import { attentionLinks } from "./attention-links.js";

const context = { session_id: sessionId.optional(), player_id: playerId.optional() };
const session = { session_id: sessionId, player_id: playerId.optional() };
const paging = {
  offset: z.number().int().min(0).max(0x100000).optional().describe("Previous next_offset."),
  limit: z.number().int().min(1).max(100).optional().describe("Page size.")
};
const cursor = { ...session, after_revision: revision };
const noInput = z.object({}).strict();
const contextInput = z.object(context).strict();
const pageInput = z.object({ ...context, ...paging }).strict();
const boundScope = { session_id: sessionId, player_id: playerId };
const roleFilter = z.string().min(1).max(4096).refine(key => !key.includes("\0") &&
  Buffer.byteLength(key, "utf8") <= 4096).optional().describe("Use templates for fleet templates, optionally template_id for designs. Other roles include colonizer, constructor and science.");
const subPage={
  list_key:z.string().regex(/^[a-z_]{1,64}(?:\.[0-9]{1,6}\.[a-z_]{1,64}){0,5}$/).optional().describe("One object's detail_lists key."),
  list_offset:paging.offset
};
const localCoord=z.number().int().min(-960383883499).max(960383883499).optional()
  .describe("Local coordinate × 100000, supply both axes with target_system_id. See local_radius_raw.");
const fleetInput = z.object({ ...context, ...paging, ...subPage, role: roleFilter, fleet_id:objectId.optional(), detail:z.boolean().optional(),
  ship_ids:z.array(objectId).min(1).max(128).refine(ids=>new Set(ids).size===ids.length).optional()
    .describe("Locate exact ship IDs in current owned fleets after delivery, merge, refit or split. Use alone with paging. An unverified ID does not establish a loss."),
  retrofit_options:z.literal(true).optional().describe("Enumerate templates. Use template_id or fleet_id for source designs, then design_id for compatible retrofit targets. This changes all matching template stages. Physical upgrades are separate."),
  template_id:objectId.optional(),design_id:objectId.optional(),target_design_id:objectId.optional(),
  composition:z.boolean().optional().describe("Use with fleet_id to compare installed designs and stages, desired quantities and paid items."),
  ship_roster:z.boolean().optional().describe("With composition=true page individual ships and their pending design IDs."),
  queued_items:z.boolean().optional().describe("With composition=true page the template's paid queue items. Omit ship_roster."),
  megastructure_offset: paging.offset.describe("Optionally also read the independent owned megastructure registry starting at this offset.")
}).strict();
const systemsInput = z.object({
  route_fleet_id:objectId.optional().describe("Find the native path from this owned fleet’s current position to system_id. Does not move the fleet."),
  purpose:z.enum(["unsurveyed","outpost","deposit","colonizable","bodies","projects","debris","science_tasks","planet_killer_targets"]).optional(),
  fleet_id:objectId.optional().describe("For purpose=planet_killer_targets, supply this fleet and system_id to check visible targets with the equipped weapon. Omit available_only to see native refusals."),
  from_system_id:objectId.optional().describe("Search origin for known hyperlane distance. Defaults to the capital."),
  max_jumps:z.number().int().min(0).max(0xffffff).optional(),
  resource:z.string().min(1).max(256).refine(s=>!s.includes("\0")&&Buffer.byteLength(s)<=256).optional()
    .describe("For deposit search, match this substring in the native deposit key."),
  species_id:objectId.optional().describe("For colonizable search, use an empire colonizer species. Defaults to the founder."),
  available_only:z.boolean().optional().describe("Native validity on this page. For unsurveyed supply science_fleet_id."),
  window_id:z.string().regex(/^map-[0-9]+-[0-9]+$/u).max(96).optional(),
  body_start:objectId.optional().describe("Copy together with offset and window_id from next_page."),
  deposit_start:objectId.optional().describe("Use the cursor from next_page for additional deposits on the same planet."),
  science_fleet_id:objectId.optional().describe("Survey eligibility for this fleet. With system_id and purpose=science_tasks, validate rift exploration, storm initiation/sustaining and gravity snares. Use available_only for legal options."),
  ...boundScope, ...paging, ...subPage, system_id:objectId.optional(), detail:z.boolean().optional(), only_unsurveyed: z.boolean().default(false),
  constructor_fleet_id: objectId.optional().describe("Check native outpost eligibility and costs with this owned constructor fleet."),
  max_distance_from_capital: z.number().int().min(0).max(0xffffff).optional()
    .describe("Shortest known hyperlane hop count from the capital, inclusive.")
}).strict();
const queueMode = {
  append_queue: z.boolean().default(false).describe("Append behind existing native or DSH orders."),
  replace_current: z.boolean().default(false).describe("Explicitly replace the entire native and DSH queue. Incompatible with append_queue.")
};
const fleetCommand = z.object({
  ...boundScope, fleet_id: objectId, ship_id: objectId.optional().describe("Optional full ID of the selected fleet member."),
  target_system_id: objectId.describe("Known destination system_id from get_star_systems."),
  ...queueMode
}).strict();
const colonyPaging = {
  offset: paging.offset.default(0),
  limit: z.number().int().min(1).max(32).default(8)
};
const colonyBuildSelection = z.object({
  starbase_id: objectId.describe("Full ID of a starbase with an eligible shipyard."),
  design_id: objectId.describe("Colony ship design from get_colony_ship_build_options."),
  species_id: objectId.describe("Species to embark, selected from the same shipyard and design option.")
}).strict();
const buildToken=z.string().regex(/^[A-Za-z0-9_.-]{1,64}$/).optional();
const militaryAction=z.object({...boundScope, fleet_id:objectId,
  action:z.enum(["stance","retreat","merge","split_template","split_ship","template_add_one","template_remove_one","upgrade","reinforce","repair","return_to_base","direct_attack","follow_fleet","clear_orders","go_mia","set_home_base"]),
  starbase_id:objectId.optional().describe("Owned and controlled starbase required for set_home_base. This preserves the template's manual flag and does not move the fleet. Also filters upgrade shipyards on reads."),
  stance:z.number().int().min(0).max(2).optional().describe("Only for stance. 0 passive, 1 aggressive, 2 evasive when the fleet class supports it."),
  fleet_ids:z.array(objectId).min(1).max(32).optional().describe("Ordered unique IDs for merge, clear_orders or go_mia. The first must equal fleet_id. Merge needs at least two. Omit other_fleet_id."),
  mia_type:z.literal("return_home").optional().describe("Required for go_mia. Use retreat for combat emergency FTL."),
  cancel_orders:z.boolean().optional().describe("Merge only. False preserves existing orders when the native game permits it."),
  target_fleet_id:objectId.optional().describe("Use a currently visible fleet. For direct_attack query role=attack_targets. For follow_fleet use role=follow_targets or another visible owned fleet."),
  append_queue:z.boolean().optional().describe("For attack, follow or upgrade. Append behind the fleet's existing orders."),
  replace_current:z.boolean().optional().describe("For attack, follow or upgrade. Replace the current and queued orders."),
  amount:z.number().int().min(1).max(65536).optional().describe("Desired ship count to add or remove in one template command. Defaults to 1."),
  stage_index:z.number().int().min(0).max(31).optional().describe("Growth stage of the template entry to edit. Use the stage reported for this design."),
  expected_desired:z.number().int().min(0).max(65536).optional().describe("Only for template changes. Require the current desired count for this design to match before dispatch."),
  expected_template_id:objectId.optional().describe("Only for template changes. Bind the edit to the fleet's exact current template, including its generation."),
  design_id:objectId.optional().describe("For template_add_one or template_remove_one, use the template row's full design ID and stage. A new row defaults to stage 0."),
  ship_id:objectId.optional().describe("Only for split_ship. Select one full ship ID in the source fleet."),
  other_fleet_id:objectId.optional().describe("Merge two controlled fleets. For a larger group use fleet_ids."),
  construction_queue_id:objectId.optional().describe("Only for upgrade. Use an owned shipyard queue_id.")
}).strict();
const diplomaticTarget = { ...boundScope, target_country_id: objectId.describe("A contacted empire from get_diplomacy.") };
const claimInput = z.object({ ...boundScope, system_id: objectId, remove: z.boolean().default(false) }).strict();
// Keep the advertised actions aligned with diplomatic_action::Supported and EnvoyOnly.
const envoyActions = ["action_improve_relation", "action_harm_relation"] as const;
const diplomaticAction = z.enum([
  ...envoyActions, ...agreementActions, ...federationActions, "action_start_proxy_war", "set_defender_war_goal", "action_offer_trade_deal", "action_vote_for_federation_law", "action_form_research_agreement", "action_break_research_agreement",
  "action_make_rival", "action_end_rivalry", "action_close_borders", "action_open_borders",
  "action_form_defensive_pact", "action_break_defensive_pact",
  "action_form_commercial_pact", "action_break_commercial_pact",
  "action_form_non_aggression_pact", "action_break_non_aggression_pact",
  "action_guarantee_independence", "action_break_guarantee",
  "action_support_independence", "action_break_support",
  "action_form_migration_pact", "action_break_migration_pact",
  "action_form_waystation_pact", "action_break_waystation_pact",
  "action_embassy", "action_recall_embassy", "action_declare_ideological_rival", "action_end_ideological_rivalry",
  "action_ask_to_join_federation", "action_leave_federation", "action_offer_federation_association_status",
  "action_add_imperial_council_member", "action_remove_imperial_council_member", "action_cancel_trade_deal",
  "action_sow_peace",
  "action_insult",
  "action_integrate_subject",
  "action_release_subject",
  "action_ask_to_be_released_subject",
  "action_cancel_subject_integration",
  "action_ask_to_leave_federation",
  "action_end_federation_association_status",
  "action_ask_for_federation_association_status",
  "action_revoke_federation_association_status",
  "action_pledge_secret_fealty",
  "action_propose_to_break_secret_fealty",
  "action_break_secret_fealty",
  "action_propose_secret_fealty",
  "action_ask_to_join_galactic_empire",
  "action_kick_from_federation",
  "action_reveal_presence",
  "action_societal_enlightenment",
  "action_stop_societal_enlightenment",
  "action_stratified_technological_enlightenment",
  "action_stop_stratified_technological_enlightenment",
  "action_open_technological_enlightenment",
  "action_stop_open_technological_enlightenment",
  "action_pre_ftl_trade",
  "action_stop_pre_ftl_trade",
  "action_open_pre_ftl_homeworld",
  "action_invite_adopt_ideology"
]);
const proposalId = z.string().regex(/^[1-9][0-9]{0,19}$/u)
  .refine(value => value.length < 20 || value <= "18446744073709551615", "Proposal ID exceeds uint64.")
  .describe("Copy proposal_id from the offer or ballot as a decimal string without numeric conversion.");
const warKey = z.string().min(1).max(4096).refine(
  key => !key.includes("\0") && Buffer.byteLength(key, "utf8") <= 4096,
  "Use the exact key from get_war_options, up to 4096 UTF-8 bytes."
);
const invitedAttackerIds=z.array(objectId).min(1).max(100)
  .refine(ids=>new Set(ids).size===ids.length,"Specify each invited empire once.")
  .describe("Ordinary declaration only. Copy the ordered country IDs from a joint get_war_options quote. Omit for no manual invitations.");
const colonyFilters = { planet_id: objectId.optional() };
const buildFilters = colonyBuildSelection.partial().shape;
const colonyQueries = {
  get_colonization_options: z.object({ ...colonyPaging, ...colonyFilters }).strict(),
  get_colony_ship_build_options: z.object({ ...colonyPaging, ...buildFilters,system_id:objectId.optional() }).strict()
};
const researchArea = z.enum(["physics", "society", "engineering"]);
const controlArea = z.enum(["all", ...researchArea.options]).default("all");
const constructionScope = z.union([objectId, z.literal("all")]).default("all")
  .describe("An owned planet_id, or all colonies of the bound empire.");
const constructionKey = z.string().min(1).max(4096).refine(
  key => !key.includes("\0") && Buffer.byteLength(key, "utf8") <= 4096,
  "Use the exact construction key from a build option, up to 4096 UTF-8 bytes."
);
const researchInput = z.object({
  ...boundScope,
  area: researchArea,
  action:z.literal("cancel").optional().describe("Cancel the exact active ordinary technology without selecting another card."),
  tech_key: z.string().min(1).max(4096).refine(
    key => !key.includes("\0") && Buffer.byteLength(key, "utf8") <= 4096,
    "Use a candidate technology key of at most 4096 UTF-8 bytes without NUL characters."
  ).optional(),
  replace_current: z.boolean().optional(),
  cancel_confirm: z.boolean().optional(),
  force: z.boolean().optional().describe("Defaults to true for selection. Omit for standalone cancellation.")
}).strict();

const domainReads = {
  get_status: "Use level=L1 with both IDs for an empire digest, outliner=true for counts and detail queries, or attention=true for country notifications and alerts. Filter by kind, use attention_id for detail, and keep window_id from next_page. On a stale window restart without a cursor. Reading details never acknowledges a wait. P0 L1 samples current status, economy, research and wars separately. P0 diagnostics report the link. For single player, after_revision adds change domains and diagnostics adds process and session counters.",
  get_economy: "Read resource balances and empire economic and population totals. For itemized monthly budgets use breakdown=true, resource_key, period=current|last, offset and limit (1-32). Set market=true to page live buy/sell quotes and monthly_trades (limit 1-32). Filter by resource_key and trade_side. Use multiplier for instant, amount and optional price (zero means no limit) for monthly. Use set_domain_control with the returned action fields.",
  get_planets: "Read owned colonies, their conditions and demographics. Omit both IDs for the colony list. A section requires exactly one owned planet_id or colony_id and implies management=true. Features scan up to 8 source positions per page, including unreadable deposits. Queue pages return up to 12 items. Continue using next_page even after an empty page. Use section=population|demographics|jobs|production|designations|ascension|resettlement|buildings|districts|zones|queue|decisions|features with offset and limit (1–32). Use demographics with period=last or current and optional species_id for monthly changes. Queue accepts queue_item_id for removal and reorder previews. Districts and zones accept district_id, zones accept zone_slot_id, buildings accept zone_id and/or building_id. Use stratum_offset to page workforce_summary across colony job strata. For jobs pass job_id to page assignment_offset or preview workforce_limit_raw and/or automated_workforce_limit_raw (absolute, 100000 per unit). For population use pop_group_id to inspect one group and assignment_offset to page its assigned_jobs. Amounts count native assignments and do not establish unemployment. For resettlement supply pop_group_id and optionally target_colony_id. Use features with deposit_id to inspect modifiers and page modifier_offset. For decisions use decision_key. Use rows[].arguments or rows[].actions[].arguments with set_domain_control and refresh after a change. Terraforming uses section=terraforming and planet_id with optional link_index or target_planet_class.",
  get_colonies: "Read the same owned colonies as get_planets, including newly established colonies and ship carriers. Use the returned planet_id for construction.",
  get_colonization_options: "Page known colonization targets, native eligibility, species habitability, costs and access. Optionally inspect a single planet_id.",
  get_colony_ship_build_options: "Read eligible shipyards, colony ship designs, species, dynamic costs and build times. Filter by system_id or a specific starbase_id. Use one row for build_colony_ship.",
  get_species: "Read the founder and templates. Use species_view=empire or galaxy for the player-visible population list. Add species_id for traits, home, and the empire default template check. Use rights=true with species_id for individual rights, or with default_rights=true for default rights and the scope of reset. Use modification=true for the native trait budget. Add species_id and template_action=create/modify with optional name (plus plural and adjective) and complete trait_keys, or apply with optional source_species_id and colony_ids, for a draft without paging. Check the target population before submitting.",
  get_research: "Read the current technology, its accumulated progress and country-adjusted total cost, and the candidate technologies for each area. auto_research_enabled is the empire's per-area game setting, independent of Hold. Pagination applies separately to each area's candidates. Set research_view=completed, saved or queue for this empire's known technologies, retained points or actual queue including projects. Filter by area and tech_key.",
  get_galaxy: "Read visible galaxy data. Use overview=true for totals, the capital and contacted map owners. map=true includes disconnected systems. Use center_system_id and jumps for a local map (defaults to 3 visible hops, capital if center omitted). Use system_id for exact lane details. Copy next_page or next_lanes. Use sectors=true for owned sector groups and sector_id or unassigned=true for their member colonies.",
  get_expansion: "Read expansion data available to the observed empire.",
  get_fleets: "Page owned fleets by filtered offset. home_starbase_id on a controlled fleet identifies a verified owned station. Null means unknown or unsupported. Use role=follow_targets for visible nonhostile contacts or attack_targets for visible hostile contacts. Supply fleet_id or detail=true for ships, travel, scientist, survey or construction progress, native queue, dsh_managed, task locks and receipts. Use fleet_id and composition=true to compare installed, desired and queued hulls by design and stage. Add ship_roster=true or queued_items=true to page exact IDs. A colonizer reports its actual colonizing_species_id.",
  get_star_systems: "Use route_fleet_id and system_id for a fleet’s route. Search by purpose=unsurveyed, outpost, deposit or colonizable with optional from_system_id and max_jumps. With system_id use purpose=bodies, projects or debris. For collection add science_fleet_id. Use science_tasks with system_id and science_fleet_id for rifts, gravity snares and cosmic storms. Follow next_page even when empty. Use system_id or detail=true for visible lanes, surveys, threats, restricted_by_empire (null if unreadable), outpost eligibility, costs and shortfalls. Check fleet reachability separately.",
  get_government: "Read government and policy choices. civics=true returns native civic points; use civic_key for an individual condition, authorities=true to list governments, or authority_key/add_civics/remove_civics for a combined draft check. Set edicts=true for activation quotes, lock-in, monthly upkeep and fund. Filter with active_only or available_only. Use discoveries=astral_actions|artifact_actions or empire_choices=shroud|tenets|ideology for their options. Use archive=true for exhibits and specimen storage, civic_targets=true for empire details and capital cost.",
  get_traditions: "Read adopted trees, traditions and ascension perks. Filter the catalog using tradition_kind=tree|tradition|ascension_perk. Unfiltered SP offset 0 includes tradition_quote with native cost, stockpile, deficit, can_cover_price and exact raw amounts for the next non-perk purchase. Definition keys alone do not prove prerequisites. Use next_definition_offset to page them.",
  get_leaders: "Read the empire roster and hiring pool. Use leader_id for paged trait_options, or add assignments=true for posts and envoy tasks. check_choices=true adds native legality for appointments and hiring. Inspect autopick_leader_traits before changing automatic selection.",
  get_diplomacy: "Page known contacts, relations, borders and treaties. For your own networks use spy_networks=true, then network_id with asset_offset or operation_offset. Read a spy_operation_id on that network with operation_asset_offset or operation_event_offset. For new operations set network_id and operation_options=true, then choose operation_key to page spy_target_id quotes (limit up to 8). Supply asset_ids and auto_accept to check the exact draft. Use diplomatic_view=federation_laws for laws, federation_votes for member votes, war_invitations for invitations to join a war. diplomatic_view=subjects gives your direct subjects and your own overlord. subject_agreements pages both directions (limit 1–32), federation and federation_associates show your federation, trade_deals and trade_terms show participant terms with deal_id. Use resolutions=true for visible resolutions, current ballots and outcomes. With the same flag choose resolution_view=members, focus (available focus resolutions only), proposals (optional resolution_key and target_country_id or ideology_id), or favors (resolution_id and optional favors). Read exact actions and costs. Check the outcome separately from recording a vote.",
  get_situations: "Read situations and special projects. Use event_chains=true with optional chain_key for active log entries, visible counters, related projects, missions and points of interest. Use projects=true or project_id for special research. Use archaeological_sites=true with optional site_id and science_fleet_id for visible excavations. Use astral_rifts=true for your pending rift stages. Add astral_rift_id or check_choices=true for native options."
} as const;
type DomainRead = keyof typeof domainReads;
const domainMethods = Object.keys(domainReads) as [DomainRead, ...DomainRead[]];
const batchMethods=[...domainMethods,"get_wars","get_control_state","get_events","get_identity",
  "get_construction_control_state","get_research_control_state","get_planet_build_options"] as const;
const constructionReadFields={
  construction_type:z.enum(["district","replace_district","building","zone","upgrade_building","repair_building","replace_building","clear_deposit_blocker"]).optional(),
  construction_key:constructionKey.optional(),building_id:objectId.optional(),deposit_id:objectId.optional(),
  zone_id:objectId.optional(),district_id:objectId.optional(),zone_slot_id:objectId.optional(),
  buildable_only:z.boolean().optional(),include_queued:z.boolean().optional(),include_built:z.boolean().optional(),
  detail:z.boolean().optional(),site_page:z.boolean().optional()
};
const batchConstruction=z.object({planet_id:objectId,...paging,...constructionReadFields}).strict();
function constructionSelectorError(a:Record<string,unknown>){
  const kind=a.construction_type;
  if(a.site_page===true&&(a.zone_id!==undefined||(kind!==undefined&&kind!=="building"&&kind!=="district")))
    return "site_page_requires_unbound_district_or_building_query";
  if(a.deposit_id!==undefined&&kind!=="clear_deposit_blocker")return "deposit_id_requires_blocker_options";
  if(kind==="replace_district"?a.zone_id!==undefined||a.district_id===undefined:a.district_id!==undefined)
    return "district_replacement_requires_district_id";
  if(kind==="zone"?a.zone_id!==undefined:a.zone_slot_id!==undefined)return "zone_slot_id_only_for_zone_construction";
  if(a.zone_id!==undefined&&(kind==="clear_deposit_blocker"||kind==="district"))return "zone_id_requires_a_building";
  if(["upgrade_building","repair_building","replace_building"].includes(String(kind))?
     a.zone_id===undefined||a.building_id===undefined:a.building_id!==undefined)return "building_action_fields_mismatch";
}
const batchInput = z.object({
  session_id: sessionId,
  player_id: playerId,
  brief:z.boolean().optional().describe("Prefer compact SP readback where available. A query may override this."),
  p0:z.literal(true).optional(),country_id:objectId.optional(),
  queries: z.array(z.object({ method: z.enum(batchMethods), ...paging, ...colonyFilters, ...buildFilters, role: roleFilter,
    ...constructionReadFields,
    brief:z.boolean().optional(), area:researchArea.optional(),operation_id:buildToken,war_id:objectId.optional(),
    only_unsurveyed: systemsInput.shape.only_unsurveyed.optional(),
    constructor_fleet_id: systemsInput.shape.constructor_fleet_id,
    max_distance_from_capital: systemsInput.shape.max_distance_from_capital }).strict()).min(1).max(8)
}).strict();

const eventCursor = z.object({
  session_id: sessionId,
  player_id: playerId,
  revision
}).strict();
const pageCursor = eventCursor.extend({
  offset: z.number().int().min(0).max(0x100000),
  country_id: objectId.optional(),
  limit: paging.limit
}).strict();
const eventsInput = z.object({
  p0:z.literal(true).optional(),country_id:objectId.optional(),
  session_id: sessionId,
  player_id: playerId,
  event_cursor: eventCursor.optional(),
  page_cursor: pageCursor.optional(),
  limit: paging.limit
}).strict();

const patchOperation = z.discriminatedUnion("op", [
  z.object({ op: z.literal("add"), path: z.string(), value: z.unknown() }),
  z.object({ op: z.literal("replace"), path: z.string(), value: z.unknown() }),
  z.object({ op: z.literal("remove"), path: z.string() })
]).refine(op => op.op === "remove" || Object.hasOwn(op, "value"), "A journal write must have a value.");
type Patch = z.infer<typeof patchOperation>;
const journalSchema = z.object({
  revision, needs_full_snapshot: z.boolean(),
  snapshot: z.object({ open_player_events: z.record(z.unknown()).nullable() }),
  updates: z.array(z.object({ revision, patch: z.array(patchOperation) }))
});

function openEventPatch(operation: Patch): Patch[] {
  const field = "/open_player_events";
  if (operation.path === "") {
    // The native journal can replace the entire game snapshot on a scope change.
    const snapshot = operation.op === "remove" ? null : operation.value;
    const value = snapshot && typeof snapshot === "object" && "open_player_events" in snapshot
      ? snapshot.open_player_events : null;
    return [{ op: "replace", path: "", value }];
  }
  if (operation.path === field) {
    return [{ op: "replace", path: "", value: operation.op === "remove" ? null : operation.value }];
  }
  if (!operation.path.startsWith(field + "/")) return [];
  // Strip one complete JSON Pointer segment, retaining escaped child keys and operation order.
  return [{ ...operation, path: operation.path.slice(field.length) }];
}

function eventChanges(reply: Response, after?: number): Record<string, unknown> {
  const parsed = journalSchema.safeParse(reply.data);
  if (!parsed.success || parsed.data.revision !== reply.revision) {
    throw new PipeError("invalid_pipe_response", "The bridge did not provide a valid open event journal.");
  }
  const { updates, snapshot, needs_full_snapshot } = parsed.data;
  if (after !== undefined && after > reply.revision) {
    throw new PipeError("invalid_cursor", "The event cursor is ahead of this session. Request a new baseline.");
  }
  const event_cursor = { session_id: reply.session_id, player_id: reply.player_id, revision: reply.revision };
  if(snapshot.open_player_events===null)
    return {event_cursor,journal_available:false,needs_full_snapshot:true,event_snapshot:null,updates:[],
      reason:"open_event_baseline_incomplete",review_method:"get_events"};
  // A gap in the native journal requires a new baseline even if all visible deltas are unrelated.
  if (after === undefined || needs_full_snapshot || updates.length !== reply.revision - after
    || updates.some((entry, i) => entry.revision !== after + i + 1)) {
    return { event_cursor, journal_available:true, needs_full_snapshot: true, event_snapshot: snapshot.open_player_events, updates: [] };
  }
  const deltas = updates.flatMap(entry => {
    const patch = entry.patch.flatMap(openEventPatch);
    return patch.length ? [{ revision: entry.revision, patch }] : [];
  });
  if(deltas.some(delta=>delta.patch.some(p=>p.path===""&&("value" in p?p.value===null:true))))
    return {event_cursor,journal_available:true,needs_full_snapshot:true,event_snapshot:snapshot.open_player_events,updates:[]};
  return { event_cursor, journal_available:true, needs_full_snapshot: false, updates: deltas };
}

interface ToolDefinition {
  method: string;
  description: string;
  input: z.AnyZodObject;
  changesState?: boolean;
}

const designVersion=z.string().min(1).max(96);
const designDraft={
  ...boundScope,base_design_id:objectId.optional().describe("Exact owned or directly referenced source. Omit for a new hull draft."),
  hull_key:constructionKey.optional().describe("New design from a designer-selectable hull. No base_design_id, quote_starbase_id, expected_version or revision_mode."),
  auto_upgrade:z.boolean().optional().describe("New ID only. Enable or disable native per-design auto-upgrades. Does not change country auto-generation."),quote_starbase_id:objectId.optional(),stage_index:z.number().int().min(0).max(31).optional().describe("Main stage index. To edit other stages in this draft, give unique additional_stages entries. All stages must pass validation."),
  name:z.string().trim().min(1).max(96).refine(s=>Buffer.byteLength(s)<=96 && !/[\u0000-\u001f\u007f]/u.test(s)),
  ...stageChanges,
  additional_stages:additionalStages.optional()
};
const instanceId=z.number().int().min(1).max(0x7fffffff);
const eventScope={...boundScope,event_instance_id:instanceId,event_token:z.string().regex(/^[1-9][0-9]{0,19}$/).optional(),
  network_id:objectId.optional(),spy_operation_id:objectId.optional()};
const nativeTools: readonly ToolDefinition[] = [
  {method:"get_pending_events",input:z.object({...boundScope,...colonyPaging,event_instance_id:instanceId.optional()}).strict(),
    description:"List verified primary events and owned subjects for the current empire. Active strategy control can pick up still-open instances at binding. Inherited dialog history may be incomplete. Check readback_complete before inferring an empty inbox. Automatic outcomes and diplomatic offers are outside this list."},
  {method:"get_event_details",input:z.object({...eventScope,...colonyPaging}).strict(),
    description:"For an active espionage event provide network_id and spy_operation_id from the operation plus event_instance_id. Otherwise provide event_token with event_instance_id. Recheck the AI occurrence, selection_available, selection_kind and allowed. Use the original option_index. A dialog_only choice leaves the event open. Unknown costs or conditions remain unknown."},
  {method:"resolve_event",changesState:true,input:z.object({...eventScope,site_id:objectId.optional(),astral_rift_id:objectId.optional(),spy_stage:z.enum(["archive","select"]).optional(),
    site_stage:z.enum(["archive","select"]).optional(),archive_operation_id:buildToken,
    option_index:z.number().int().min(0).max(63),commit:z.literal(true)}).strict(),
    description:"Use the original event_instance_id and option_index. A primary event needs event_token. Refresh the token after dialog_only. Archaeology needs site_id. Rift stages use astral_rift_id from get_situations(astral_rifts=true) and the same site_stage protocol. Espionage needs network_id and spy_operation_id. In solo continue an archived choice only when its original receipt allows, using the same operation_id. In paired play send site_stage or spy_stage as archive first. After confirmed dual archive use select with the same target, event and option, the archive_operation_id and a new operation_id. Never replay an unknown submission."},
  {method:"get_ship_designs",input:z.object({...boundScope,...colonyPaging,...subPage,
    layout_view:z.enum(["stages","sections","core_components","slots"]).optional(),
    stage_index:z.number().int().min(0).max(255).optional(),section_index:z.number().int().min(0).max(255).optional(),
    expected_version:designVersion.optional(),
    reference_offset:z.number().int().min(0).max(1048576).optional(),reference_limit:z.number().int().min(1).max(128).optional(),
    design_id:objectId.optional(),hull_key:constructionKey.optional(),detail:z.boolean().optional()}).strict(),
    description:"Single-player observer reads use session_id and player_id. Omit p0 and country_id. Page current domestic designs and referenced_noncurrent_design_ids. Query one ID plus reference_offset/reference_limit for its ship, template and yard references. A full design_id reads stages, sections, installed slots, power and a shipyard quote when available. For large designs use layout_view=stages, sections, core_components or slots. Pass stage_index to inspect a stage and section_index for slots. Use expected_version from an owned layout page to detect changes. Never substitute a same-name design."},
  {method:"get_ship_design_options",input:z.object({...boundScope,...colonyPaging,...subPage,
    category:z.enum(["hulls","sections","components"]),hull_key:constructionKey.optional(),section_key:constructionKey.optional(),
    component_key:constructionKey.optional(),slot_key:constructionKey.optional(),set_key:constructionKey.optional(),
    base_design_id:objectId.optional(),stage_index:z.number().int().min(0).max(31).optional(),
    section_index:z.number().int().min(0).max(255).optional(),slot_index:z.number().int().min(0).max(511).optional(),
    available_only:z.boolean().optional(),detail:z.boolean().optional()}).strict(),
    description:"Read the active hull, section or component catalog. designer_selectable is independent of current production and existing blueprints. Filter components by set_key. Use hull_key + stage_index for a fresh native layout or base_design_id + stage_index for an owned design. To select sections supply section_index. For components supply both section_index and slot_index, or neither for core. After changing sections use section_key + slot_key without indices for structural matches. Size and type matches still require a complete design check."},
  {method:"validate_ship_design",input:z.object({...designDraft,revision_mode:z.enum(["save_as_new_design","native_replace","native_template_replace","native_component_edit"]).optional(),expected_version:designVersion.optional()}).strict(),
    description:"Choose exactly one source: hull_key for a new hull or base_design_id for a copy or revision. Check hull power and stages before saving. Quote a saved ID at a specific yard. A retired design with save_as_candidate=true can seed a new ID without expected_version or revision_mode. Provide all slots for changed sections. Use expected_version for revision. quote_starbase_id checks a domestic stage 0 military draft against that shipyard. SP native_component_edit needs an unused single-stage military design, its literal name, 1-512 occupied slots, expected_version and quote_starbase_id. No save or automatic upgrade."},
  {method:"update_ship_design",changesState:true,input:z.object({...designDraft,base_design_id:objectId,revision_mode:z.enum(["save_as_new_design","native_replace","native_template_replace","native_component_edit"]).optional(),expected_version:designVersion,commit:z.literal(true)}).strict(),
    description:"By default save a new ID and retain the original. native_replace retires the current design and creates a new ID. Supply replace_name_argument as name, auto_upgrade per new design. Paid builds keep the old cost and design. Only explicit native_template_replace can retarget referenced templates and pending ship upgrades to a new ID. SP native_component_edit preserves the same full ID on an unused literal-name single-stage military design. For same-ID changes edit 1-512 occupied slots, keep the name and supply quote_starbase_id. No refit. Check references, version and exact quote. Never repeat uncertain commits."},
  {method:"create_ship_design",changesState:true,input:z.object({...designDraft,revision_mode:z.literal("save_as_new_design").optional(),commit:z.literal(true)}).strict(),
    description:"Save a new ID from a designer-selectable hull_key, a current design or a directly referenced save_as_candidate after native draft and conflict checks. No editing or replacing. Use only a confirmed new design_id. Never replay an uncertain save."},
  { method: "get_connection", input: noInput, description: "Check the local plugin pipe and current game availability." },
  {method:"get_armies",input:z.object({...boundScope,...colonyPaging,detail:z.boolean().optional(),
    army_id:objectId.optional(),planet_id:objectId.optional(),fleet_id:objectId.optional(),
    army_settings:z.literal(true).optional(),garrison_actions:z.literal(true).optional()}).strict(),
    description:"Page the bound empire's armies. Use planet_id with army_settings=true for recruitment and deployment settings, or garrison_actions=true for embark-all and disband checks."},
  {method:"get_army_recruit_options",input:z.object({...boundScope,...colonyPaging,detail:z.boolean().optional(),residents_only:z.literal(true).optional(),
    planet_id:objectId,army_type:constructionKey.optional(),species_id:objectId.optional(),build_token:buildToken}).strict(),
    description:"Use residents_only=true to page residents at an owned planet_id. Omit residents_only and supply the selected species_id to check recruitment options and prices. Use build_token to read one delivery. No commit. Submit only via ai_player_recruit_army."},
  {method:"recruit_army",changesState:true,input:z.object({...boundScope,planet_id:objectId,army_type:constructionKey,
    species_id:objectId,build_token:buildToken.unwrap(),commit:z.literal(true)}).strict(),
    description:"Recruit one native-eligible army at an owned colony. Use a unique build_token per unit. Track queue_item_id and army_recruited. Never retry an uncertain submission."},
  {method:"get_invasion_options",input:z.object({...boundScope,...colonyPaging,detail:z.boolean().optional(),
    planet_id:objectId.optional(),fleet_id:objectId.optional(),append_queue:z.boolean().optional(),replace_current:z.boolean().optional()}).strict(),
    description:"Check known colonies for a transport fleet. Use planet_id for one destination. Native hostility to the current controller selects land or invade. A busy fleet requires append_queue or replace_current. A remote target may require travel."},
  {method:"embark_army",changesState:true,input:z.object({...boundScope,army_id:objectId,planet_id:objectId,commit:z.literal(true)}).strict(),
    description:"Embark one idle ground army from this owned planet. Recheck ship and fleet references after confirmation. No combat retreat, invasion, automatic movement or retry."},
  {method:"order_army_action",changesState:true,input:z.object({...boundScope,action:z.enum(["move","embark","embark_all","disband","land","invade","retreat"]),
    army_id:objectId.optional(),fleet_id:objectId.optional(),target_system_id:objectId.optional(),planet_id:objectId.optional(),
    ground_combat_id:objectId.optional(),commit:z.literal(true).optional(),append_queue:z.boolean().optional(),replace_current:z.boolean().optional()}).strict(),
    description:"Move uses fleet_id and target_system_id. Other actions require planet_id and commit=true. Omit army_id for embark_all. Land and invade order the entire fleet with an optional append_queue or replace_current flag. Retreat requires ground_combat_id. Query the original operation_id for troops, casualties and control."},
  { method: "get_capabilities", input: noInput, description: "Inspect bridge capabilities and mcp_tools, including aliases and per-tool mp_supported. P0 eligibility is checked separately for each action." },
  { method: "get_session", input: z.object({session_id:sessionId.optional()}).strict(), description: "用户明确要求玩群星时优先在本轮使用原生 get_goal/create_goal。只读查询 is_multiplayer、writes_allowed、lifecycle_state、session_generation、civilization_fingerprint、时钟及 event_cursor。联机隔离实验请另核 P0 身份。主菜单或退出结束目标，切档或绑定丢失须重新确认。" },
  { method: "list_empires", input: pageInput.extend({
    empire_name:z.string().trim().min(1).max(256).optional()
      .describe("Exact visible name with session_id. A limit hint does not restrict the duplicate check."),
    prepare_country_id:objectId.optional().describe("Only after an unambiguous user selection of independent AI C. Prepare MP pairing without granting control or writes.")
  }), description: "Resolve a visible empire name with session_id and empire_name first. Missing or duplicate matches must be clarified. In MP use prepare_country_id separately for only this AI. Recheck session P0 before separate consent-bound Hold." },
  {
    method: "observe_empire", input: z.object({ session_id: sessionId, country_id: objectId }).strict(),
    changesState: true, description: "Bind an authorized living AI empire in single player by full ID. Copy the exact observer-… player_id from this reply or summary into subsequent calls, never session_id. If truncated read get_session(brief=true). A new world or human control revokes access. Never rebind automatically."
  },
  {
    method: "clear_observation", input: z.object({ session_id: sessionId, player_id: playerId }).strict(),
    changesState: true, description: "Explicitly unbind the same SP observer. After a full-strategy stop this requires confirmed handback, unchanged native control and no newer operation. Existing native orders continue without DSH tracking."
  },
  { method: "get_identity", input: contextInput, description: "Read the identity of the current observation context." },
  { method: "get_control_state", input: contextInput.extend({operation_id:buildToken,army_receipt_offset:z.number().int().min(0).max(4096).optional(),diplomatic_receipt_offset:z.number().int().min(0).max(262144).optional(),
      detail_receipt_offset:z.number().int().min(0).max(1048576).optional(),detail_version:z.string().regex(/^[0-9]{1,20}$/).optional(),inspect_method:z.string().regex(/^[a-z_]{1,64}$/).optional()}), description: "Read binding, holds and original receipts. For embark_all, page with army_receipt.next_offset as army_receipt_offset and the same operation_id. For long deals or agreements copy diplomatic_receipt.next_offset to diplomatic_receipt_offset with the same operation_id. For other long orders use next_receipt or copy detail_receipt.next_offset and version to detail_receipt_offset and detail_version. If restarted, discard older pages. Paths use exact keys and zero-based indices. Join string_fragment values by byte_offset. In P0 use p0=true and the paired country_id. After a hot join, read prior_pair_operation_ids using the current pair. Never replay old orders or infer control from them. SP inspect_method=set_empire_control_mode checks readiness without taking control. In P0 use inspect_method for business eligibility. Full strategy requires strategy_ready. After release verify p0.tail_confirmed and p0.tail_turn." },
  {
    method: "set_research", input: researchInput, changesState: true,
    description: "Choose an active card by area and tech_key. SP replace_current=false queues a preference for a busy area without cancellation. A replacement can include expected_current_tech_key from that area. To cancel only, use action=cancel, area, expected_current_tech_key and operation_id under research Hold. Omit tech_key, force and replacement flags. Read the original receipt for point conservation. For P0 replacement require research Hold, replacement_eligible, replace_current=true and cancel_confirm=true. One operation_id covers cancellation and selection. Query that ID until both stages are confirmed. Never resubmit after an unknown result."
  },
  {
    method: "set_research_mode",
    input: z.object({ ...boundScope, mode: z.enum(["native", "preference", "manual_hold"]), area: controlArea }).strict(),
    changesState: true, description: "Set the research mode on all three areas by default, or on a single area."
  },
  {
    method: "release_research_control", input: z.object({ ...boundScope, area: controlArea }).strict(),
    changesState: true, description: "Release research control and pending instructions while preserving in-progress research. Defaults to all areas. Explicit research-only P0 release can request seal_after_release."
  },
  {
    method: "get_research_control_state", input: z.object(boundScope).strict(),
    description: "Read all research controls and the cursor. In SP, use brief=true and compare points_before_cancel.progress_raw to old_saved_after_cancel_raw in last_replacement. Check stored_raw separately for the area's reserve. Omit brief for full evidence."
  },
  {
    method: "get_planet_build_options", input: z.object({
      ...boundScope, planet_id: objectId, offset: paging.offset.default(0), limit: paging.limit.default(4),
      ...constructionReadFields
    }).strict(),
    description: "Page district and building options. Pass site_page=true for locations or follow a returned construction_sites[].site_query. Continue sparse_page with next_page even on empty results. For replace_district supply a source district_id from get_planets management=true section=districts. Use construction_type=zone for district specialization, optionally zone_slot_id, and inspect current_zone_key plus buildings_in_current_zone before replacing a zone. For upgrade_building, replace_building or repair_building, use the existing building_id, zone_id and planet_id from get_planets management=true. Repair keeps the original key. Use construction_key to diagnose a specific definition."
  },
  {
    method: "queue_construction", changesState: true,
    input: z.object({
      ...boundScope, planet_id: objectId,
      construction_type: z.enum(["district", "building"]).describe("Use the type on the selected get_planet_build_options row."),
      construction_key: constructionKey.describe("For district, pass the district key. For building, pass the building key from the same option as zone_id."),
      force: z.boolean().default(true),
      zone_id: objectId.optional().describe("Required for building: the full zone_id from that building's get_planet_build_options row. Omit for district.")
    }).strict(),
    description: "Queue construction on a planet or ship colony. For clear_deposit_blocker supply deposit_id and planet_id from the quoted option. A construction key alone cannot identify a deposit. An order still requested can be cancelled by releasing control before submission. For replace_district supply district_id, target construction_key, commit=true. One level is removed from the source. For zone use zone_slot_id, construction_key and commit=true. Replacing a zone can displace buildings. For ordinary district and building omit commit and building_id. In P0 include confirm=true and operation_id. A district requires its district key. A building requires both its building key and the zone_id from get_planet_build_options. Save order_id and status. The receipt includes accepted_date, earliest_execution_date and planned_execution_track (next_day). submitted_date stays null until actual submission. SP retries return the in-flight order. For another copy of an ordinary district or building use queue_another=true and a fresh operation_id. Reuse that operation_id on retry."
  },
  {
    method: "set_construction_mode", changesState: true,
    input: z.object({ ...boundScope, mode: z.enum(["native", "preference", "manual_hold"]), planet_id: constructionScope }).strict(),
    description: "Single-player construction mode or explicit P0 Host Hold. For ongoing whole-empire control of independent AI C use manual_hold, scope=full_strategy, confirmed_roster and confirm. "+pairedMandate+" Resume the drill with the original prefix and parameters."
  },
  {
    method: "release_construction_control", changesState: true,
    input: z.object({ ...boundScope, planet_id: constructionScope }).strict(),
    description: "Clear unexecuted construction instructions and restore native building and district choices. Existing queue items continue. Release P0 full_strategy with matching scope. seal_after_release waits for two later shared simulation turns."
  },
  {
    method: "get_construction_control_state", input: z.object(boundScope).strict(),
    description: "Read empire and per-colony modes, pending, active and terminal orders, native_build_attempts_seen, native_attempts_blocked, native_attempts_allowed, dsh_orders_allowed and last_native_attempt_date, last_native_attempt_type, last_native_attempt_result. Recheck receipts here after switching observation."
  },
  {
    method: "order_fleet_move", input: fleetCommand.extend({target_system_id:objectId.optional(),target_x_raw:localCoord,target_y_raw:localCoord,
      action:z.enum(["orbit_planet","use_bypass","explore_bypass","cancel"]).optional(),planet_id:objectId.optional(),native_order_id:objectId.optional(),
      bypass_id:objectId.optional(),destination_bypass_id:objectId.optional(),commit:z.literal(true).optional()}), changesState: true,
    description: "Move an owned fleet to a known star system. Use orbit_planet with planet_id, explore_bypass with bypass_id, or use_bypass with bypass_id and target_system_id. Select destination_bypass_id for ambiguous links. To remove one move, automation or task copy the order's cancel_arguments from get_fleets. Actions require commit=true. For a busy fleet choose append_queue or replace_current."
  },
  {
    method: "order_survey", input: fleetCommand.extend({target_system_id:objectId.optional(),action:z.enum(["assign_scientist","research_anomaly","auto_survey","excavate_site","collect_data"]).optional(),
      automation_options:z.array(z.enum(automationOptions)).min(1).max(automationOptions.length).optional()
        .describe("auto_survey only. Choose distinct activities for one fleet. Omit for survey. Constructors require station options."),
      planet_id:objectId.optional(),site_id:objectId.optional(),project_id:objectId.optional(),leader_id:objectId.optional(),commit:z.literal(true).optional()}), changesState: true,
    description: "For ordinary survey omit action and use fleet_id with target_system_id or planet_id. Both IDs must match if supplied. Check survey_commits [order ID, holder kind, holder ID] for work by this ship. Actions require commit=true. Excavation uses site_id. research_anomaly uses either planet_id or target_system_id. collect_data uses either project_id or target_system_id. Both support append_queue or replace_current. Check anomaly_finishes, unqueued_anomaly_planet_ids and unqueued_project_ids for partial system orders."
  },
  {
    method: "get_special_expansion_options",
    input: z.object({...boundScope, fleet_id:objectId.optional(), ship_id:objectId.optional(), target_system_id:objectId.optional(), planet_id:objectId.optional(),toward_system_id:objectId.optional(), megastructure_id:objectId.optional(), type:constructionKey.optional(), station_type:z.enum(["all","mining_station","research_station","observation_station"]).optional(), menu_only:z.boolean().optional(), site_offset:objectId.optional(),site_limit:z.number().int().min(1).max(16).optional(),offset:z.number().int().nonnegative().optional(), limit:z.number().int().min(1).max(16).optional(), ...queueMode}).strict(),
    description: "Use menu_only=true with fleet_id or ship_id for the native builder menu and costs. Find sites with a type or station_type=all for orbital stations. Copy next_page even on an empty page. Site paging may continue within the same offset. Use megastructure_id for upgrades, dismantling and progress."
  },
  {
    method: "order_build_special_expansion", changesState:true,
    input: z.object({...boundScope, fleet_id:objectId.optional(), target_system_id:objectId.optional(), type:constructionKey.optional(), planet_id:objectId.optional(),toward_system_id:objectId.optional(), megastructure_id:objectId.optional(), action:z.enum(["cancel","upgrade","dismantle","abort_dismantle"]).optional(),native_order_id:objectId.optional(),commit:z.literal(true).optional(), ...queueMode}).strict(),
    description: "Build with fleet_id, type and a selected site. To cancel one megastructure or orbital station order use action=cancel, fleet_id, native_order_id and commit=true from the builder's native_orders. Upgrade with megastructure_id, type and commit=true. Use dismantle or abort_dismantle with megastructure_id and commit=true only. Look up the original order for progress and result."
  },
  {
    method: "order_build_outpost", input: fleetCommand.extend({station_type:z.enum(["mining_station","research_station","observation_station"]).optional(),planet_id:objectId.optional()}), changesState: true,
    description: "For an orbital station use station_type and planet_id together, plus fleet_id and target_system_id. Omit both for a system outpost. Check the native quote, resource deficits and queue first. Append or explicitly replace, never both. Completion requires a finished starbase and national ownership."
  },
  {
    method: "order_colonization", changesState: true,
    input: z.object({ ...boundScope, fleet_id: objectId, planet_id: objectId, ...queueMode }).strict(),
    description: "Send an owned colony ship to a planet with the species already aboard. A busy fleet is protected by default. Append or explicitly replace, never both. Follow colonization_started through landing and wait for colonization_completed before building on the new colony."
  },
  {
    method:"get_wars",input:z.object({...boundScope,war_id:objectId.optional()}).strict(),
    description:"Read active wars of the bound empire with known participants and native exhaustion. Supply war_id for one active war. active_war_found=false does not imply peace; null means unknown."
  },
  {
    method: "get_diplomatic_actions", input: z.object({...diplomaticTarget,...paging,stacks:z.number().int().min(1).max(0x7fffffff).optional(),favors:z.number().int().min(1).max(0x7fffffff).optional(),deal_id:objectId.optional(),attackers:proxyAttackers.optional(),trade:bilateralTrade.optional(),
      terms_offset:z.number().int().min(0).max(262144).optional(),
      trade_clause:z.enum(["resources","actions","specimens","systems","leaders","fleets"]).optional(),
      trade_side:z.enum(["give","receive"]).optional(),law_key:constructionKey.optional(),agreement:subjectAgreement.optional(),federation:federationDraft.optional(),
      limit:paging.limit.describe("At most 32 actions per native page."),check_choices:z.literal(true).optional(),action:z.string().regex(/^[a-z0-9_]{1,128}$/).optional(),available_only:z.boolean().optional()}).strict(),
    description: "Read native diplomatic actions for the contacted empire, including script actions without a submission adapter. Eligibility, cost and acceptance are separate. For action_start_proxy_war quote the target and an ordered attackers array from get_war_options(proxy_war=true). For action_invite_to_federation or action_vote_for_federation_type specify a target to list types, then quote federation with type_key and name. Use {} to invite into an existing federation. For action_offer_trade_deal select trade_side=give or receive and a trade_clause to browse candidates. The specimens give menu may include own_exhibit and own_specimen_auto_buy. A null value means unknown. Quote the complete trade separately with action and target_country_id. For action_cancel_trade_deal use deal_id and the other empire from diplomatic_view=trade_deals. For action_vote_for_federation_law supply the federation president as target_country_id and law_key. For subjugation or renegotiation supply agreement with the native preset or agreement_id and exact terms. Omit offset, limit and available_only for drafts. To read a long quote reuse its entire draft and set terms_offset from next_terms_page."
  },
  {
    method: "get_diplomatic_offers", input: z.object({...boundScope,...colonyPaging,actor_id:objectId.optional(),proposal_id:proposalId.optional(),terms_offset:z.number().int().min(0).max(262144).optional()}).strict(),
    description: "Page current incoming offers. Filter by actor_id or exact decimal proposal_id. For long offers use proposal_id with terms_offset, walking next_terms_page. Each term retains its source path. Check terms_complete, can_accept and can_reject before responding."
  },
  {
    method: "get_claim", input: claimInput,
    description: "Check native legality and influence cost for adding or removing one claim level on a known system."
  },
  {
    method: "claim", input: claimInput, changesState: true,
    description: "Add one claim level, or set remove to true to remove one. Check get_claim first. Never retry an unknown outcome."
  },
  {
    method: "get_war_options",
    input: z.object({ ...diplomaticTarget, war_id: objectId.optional(), defender_war_goals:z.literal(true).optional(), proxy_war:z.literal(true).optional(), attacker_country_id:objectId.optional(),
      war_goal:warKey.optional(),casus_belli:warKey.optional(),invited_attacker_ids:invitedAttackerIds.optional(), ...colonyPaging }).strict(),
    description: "Page valid casus belli and war goal pairs. Repeat with both war_goal and casus_belli for ordinary invitations and willingness. Add invited_attacker_ids to quote the combined declaration. For proxy_war=true browse attackers, then add attacker_country_id for goals. Supply war_id for peace or add defender_war_goals=true for defender goals. Follow next_offset."
  },
  {
    method: "propose_diplomatic_action", changesState: true,
    input: z.object({ ...diplomaticTarget, action: diplomaticAction, stacks:z.number().int().min(1).max(0x7fffffff).optional(),favors:z.number().int().min(1).max(0x7fffffff).optional(),deal_id:objectId.optional(),war_id:objectId.optional(),casus_belli:warKey.optional(),war_goal:warKey.optional(),attackers:proxyAttackers.optional(),trade:bilateralTrade.optional(),law_key:constructionKey.optional(),agreement:subjectAgreement.optional(),federation:federationDraft.optional(),
      envoy_id: objectId.optional().describe("Required only for action_improve_relation or action_harm_relation.") }).strict(),
    description: "Quote any favors with the exact action and target before submission. For action_sow_peace quote stacks first and reuse the count. Omitting it requests one. For action_start_proxy_war use the exact quoted attackers and target. Registration confirms initiation only. For set_defender_war_goal copy the target, war_id, war_goal and casus_belli from a valid defender_war_goals row of get_war_options. Other actions use get_diplomatic_actions. Include the complete quoted federation object when founding, inviting or voting to change type. For action_offer_trade_deal use the same trade draft as the exact quote. For action_cancel_trade_deal copy the quoted deal_id and target. For action_vote_for_federation_law supply the quoted president ID and law_key. For a subject agreement use the same quoted agreement and target. The recipient may still decline."
  },
  {
    method: "respond_diplomatic_offer", changesState: true,
    input: z.object({ ...boundScope, actor_id: objectId, proposal_id: proposalId, accept: z.boolean(), federation_vote:z.literal(true).optional(), war_invitation:z.literal(true).optional() }).strict(),
    description: "Accept or decline one pending offer from get_diplomatic_offers. Use federation_vote=true for federation_votes or war_invitation=true for war_invitations from get_diplomacy. Omit both for ordinary offers. Match the proposing actor and exact decimal ID. Never replay a historical event."
  },
  {
    method: "declare_war", changesState: true,
    input: z.object({ ...diplomaticTarget, casus_belli: warKey, war_goal: warKey,invited_attacker_ids:invitedAttackerIds.optional() }).strict(),
    description: "Use a valid get_war_options pair. To invite additional attackers copy the full joint quote. Inspect the original ballot separately from the current visible sides in get_wars. Absence does not imply refusal."
  },
  {
    method: "offer_peace", changesState: true,
    input: z.object({ ...diplomaticTarget, war_id: objectId,
      peace_status: z.enum(["status_quo", "surrender", "demand_surrender"]) }).strict(),
    description: "Submit a valid peace option for this war and target from get_war_options. Check the resulting war state before acting again."
  },
  {
    method:"get_military_action",input:militaryAction.extend({system_id:objectId.optional(),
      offset:paging.offset,limit:z.number().int().min(1).max(32).optional()}),
    description:"Requires fleet_id AND action, plus action-specific targets. For set_home_base supply starbase_id from starbase_management=true and check the current template. For action upgrade omit construction_queue_id to list eligible shipyard queues by starbase_id or system_id. Copy one exact queue ID into the order. append_queue and replace_current are mutually exclusive. To inspect fleet status use get_fleets with fleet_id and detail=true. Check a specific native military order without executing it. Only confirmed legal orders can be submitted."
  },
  {
    method:"order_military_action",input:militaryAction, changesState:true,
    description:"For set_home_base use the exact fleet_id and starbase_id from get_military_action. Verify home_starbase_id on the same template. For clear_orders and go_mia (mia_type=return_home), inspect fleet_results for each selected fleet. A scheduled return only confirms MIA began. Edit a specific template design and stage with template_add_one or template_remove_one, design_id, stage_index and optional amount. Use expected_template_id and expected_desired to detect a changed row. Reducing a row to zero also cancels that row's paid construction orders. Preview affected_queue_items with get_military_action and verify refunds separately. Installed hulls remain in the fleet. Use split_template for a surplus, split_ship for a single ship, or merge with other_fleet_id. Retreat can interrupt orders. Use order_fleet_move for movement. Do not retry unknown outcomes."
  },
  {
    method:"get_military_ship_build_options",
    input:z.object({...boundScope,...colonyPaging,starbase_id:objectId.optional(),design_id:objectId.optional()}).strict(),
    description:"Read owned shipyards, ordinary or special military and civilian designs, costs, queue IDs and build times. Filter by system_id or starbase_id. Use starbase_management=true without design_id or ship_role to view owned starbases, slots and queues. Page category build_queue or shipyard_queue with starbase_id."
  },
  {
    method:"build_military_ship",changesState:true,
    input:z.object({...boundScope,starbase_id:objectId,design_id:objectId,build_token:buildToken}).strict(),
    description:"Build military or civilian ships from a quoted design. Use distinct build_token values for parallel identical orders. Track ship_completed by order_id and ship_id."
  },
  {
    method: "build_colony_ship", changesState: true,
    input: colonyBuildSelection.extend({...boundScope,build_token:buildToken}),
    description: "Order colony ships for the selected shipyard, design and species. Use the returned order_id to track colony_ship_completed and read the new fleet_id and ship_id."
  },
  {
    method: "set_fleet_control", changesState: true,
    input: z.object({ ...boundScope, fleet_id: objectId, dsh_managed: z.boolean() }).strict(),
    description: "Explicitly manage or release one science, constructor or colonizer fleet across tasks. A single order alone has no lasting hold. Existing active orders keep their task protection."
  },
  {
    method: "set_domain_control", changesState: true,
    input: z.object({ ...boundScope, domain: z.enum(["expansion_hold","exploration_hold","construction_hold","research_hold","colonization_hold","colonizer_build_hold","special_expansion_hold","ship_construction","military","diplomacy","army_recruitment","army_transport","army_combat","event_resolution"]), enabled: z.boolean() }).strict(),
    description: "Use SP domain and enabled for control. Business actions require an active SP full strategy hold or a P0 set_domain_control grant, plus operation_id, action and commit=true. Use confirm=true in P0 and for SP actions requiring it in discovery. Use auto_research with area and enabled for a game preference only. Use set_system_restriction with system_id and restricted from restriction_check. Use get_species rights=true to preview set_species_right with species_id, right_group and right_key. For set_default_species_right preview default_rights=true and omit species_id. Use begin_uplifting with species_id to create a native uplift project. Track project creation and species conversion separately. Use set_default_species with species_id to choose the preferred template of its species family. Use reset_species_rights with either species_id or all_species=true after inspecting reset_check. Use get_planets management=true for set_colony_designation or clear_colony_designation (section=designations), ascend_colony (section=ascension), resettle_pop (section=resettlement, one native batch) or read section=jobs for set_job_limit and set_automated_job_limit (absolute workforce_limit_raw, 100000 per unit) or set_favorite_job (favorite boolean, may displace the preference in the same stratum). Use colony_id and job_id. See management=true for toggle_building (building_enabled boolean), downgrade_building, destroy_building, destroy_district or enact_decision. Use starbase_upgrade_platforms with starbase_id for all eligible defense platforms, after reviewing platform_upgrade. For starbase_construction and starbase_dismantle use shipyard military starbase_management=true. Supply starbase_id, category, construction_key and slot_index except for upgrade and platform. For platform use the quoted design ID as a decimal construction_key. Dismantle needs the installed key. Use get_government edicts=true for edict_add or edict_remove with edict_key. For market_trade or monthly_trade_add/update/remove read get_economy market=true. A monthly update without price clears the per-unit limit. auto_ship_design needs auto_generate boolean (enabling may change current designs). policy needs group_key and option_key, hire_leader and dismiss_leader need leader_id, choose_leader_trait uses leader_id and a native trait_key, set_autopick_leader_traits needs the target autopick boolean, assign_envoy, recall_envoy, change_envoy_task, assign_fleet_leader and unassign_fleet_leader use get_leaders assignment_options, queue changes need queue_item_id, tradition or ascension_perk needs tradition_key and situation needs situation_id and approach_key. For retrofit_fleet_template review get_fleets(retrofit_options=true), including all affected stages and paid deliveries. For community actions copy a selectable action from get_diplomacy with resolutions=true and review its target. For start_spy_operation use the target quote from get_diplomacy(spy_networks=true, operation_options=true). A start confirms creation only. For cancel_spy_operation or set_spy_operation_auto_accept inspect the selected spy_operation_id and network_id. Use a hired leader_id with assign_council(position_id), assign_governor(colony_id) or assign_general(army_id). For a transfer include previous_location_type and previous_location_id. To replace an incumbent include replace_leader_id. To vacate use unassign_council, unassign_governor or unassign_general with the exact incumbent and post ID. Check cooldown and read back both slots. Colonization and colony ship construction have independent holds. expansion_hold covers outposts. special_expansion_hold covers native open-space builds. military controls supported combat fleet commands. ship_construction covers ordinary military ships independently. diplomacy covers supported diplomatic actions. Army recruitment, transport and combat are independent. event_resolution can defer new ordinary primary country events while connected. Read preselection_armed and deferred_ai_visits. Other AI events can proceed."
  },
  {
    method: "set_empire_control_mode", changesState: true,
    input: z.object({ ...boundScope, mode: z.enum(["native","hybrid","full_control"]),
      scope:z.literal("full_strategy").optional(),confirm:z.literal(true).optional(),country_id:objectId.optional(),
      managed_actions: z.array(z.enum(["research_selection","colony_construction","science_ship_move_survey","constructor_move_outpost","colonization","colonizer_build","special_expansion","ship_construction","military","diplomacy","army_recruitment","army_transport","army_combat","event_resolution"])).max(14).refine(v=>new Set(v).size===v.length,"Duplicate managed action.").optional()
        .describe("Only for hybrid. Supply the desired domain holds or omit to keep current choices.") }).strict(),
    description: "For explicit single-player whole-empire authorization use mode=full_control, scope=full_strategy, confirm=true and the bound country_id. Without scope apply only the action preset. On user stop, native releases holds and unsubmitted tasks. Check release_readback.confirmed for actual handback, never repeat across sessions. Full control manages only supported actions applicable to this empire. Review managed_actions, native_actions, unsupported_actions and inapplicable_actions."
  },
  ...domainMethods.map(method => ({
    method, description: domainReads[method], input: method === "get_status" ? contextInput.extend({
      level:z.literal("L1").optional(),diagnostics:z.boolean().optional(),after_revision:revision.optional(),
      outliner:z.literal(true).optional(),attention:z.literal(true).optional(),kind:z.enum(["notification","alert"]).optional(),
      attention_id:z.string().regex(/^[A-Za-z0-9_-]{1,96}$/u).optional(),window_id:z.string().regex(/^[A-Za-z0-9_-]{1,96}$/u).optional(),
      offset:z.number().int().min(0).max(1048576).optional(),limit:paging.limit.describe("At most 48 attention items per native page.")}) :
      method === "get_fleets" ? fleetInput : method === "get_star_systems" ? systemsInput :
      method === "get_colonization_options" || method === "get_colony_ship_build_options" ?
        colonyQueries[method].extend(boundScope) : l2Input(method,pageInput.extend(subPage))
  })),
  { method: "get_changes", input: z.object(cursor).strict(), description: "Read changes after a revision. P0 reads only the control journal and needs after_revision paired with event_cursor. Use wait_for_update to acknowledge delivery." }
];

type ToolArguments = { session_id?: string; player_id?: string } & Record<string, unknown>;

// The roster carries current posts. Each leader's destination list has its
// own native cursor, so it is exposed as a drill-down, not an N+1 scan.
export function leaderPage(source:Record<string,unknown>,assignments:boolean,available:boolean){
  const page={...source};
  if(assignments)page.assignments_view={scope:"current_posts",rows:"hired_leaders",
    options:{method:"get_leaders",params:{assignments:true},requires:["leader_id"]}};
  if(!available)return page;
  const pool=source.non_roster_candidates;
  if(!Array.isArray(pool)){
    page.hiring_filter={status:"unavailable",reason:"candidate_page_unavailable"};return page;
  }
  const pending:unknown[]=[];
  const eligible=pool.filter(row=>{
    const valid=row?.hire_check?.native_valid;
    if(typeof valid!=="boolean")pending.push(row?.leader_id??null);
    return valid===true;
  });
  page.non_roster_candidates=eligible;
  page.hiring_filter={status:pending.length||source.recruitment_pool_available===false?"incomplete":"ok",
    checked:pool.length-pending.length,eligible:eligible.length,...(pending.length?{unchecked_leader_ids:pending}:{})};
  if(pending.length||source.recruitment_pool_available===false)page.candidate_readback_complete=false;
  return page;
}

function toolResult(value: Record<string, unknown>, isError = false): CallToolResult {
  const result_scope=resultScope(value);
  const original=value.data as Record<string,unknown>|undefined;
  value=bounded(value);
  // DSH can shorten prior tool output in its conversation history. Keep the
  // live scope and the exact continuation at the front of each receipt.
  if(value.data&&typeof value.data==="object"&&!Array.isArray(value.data)){
    const d=value.data as Record<string,unknown>;
    if(original?.next_receipt)for(const key of ["operation_id","operation_phase","next_receipt"]){
      if(d[key]===undefined&&original[key]!==undefined)d[key]=original[key];
    }
    const head=["next_wait","operation_id","operation_phase","next_receipt","site_selection_next","site_selection_lookup","spy_selection_next","spy_selection_lookup","reason","submitted","release_readback","goal_next",
      "pending_stage","next_action","resume_tool","stop_requested","decision_input","resume_pair","unacknowledged_pair",
      "p0_stop","p0_resume_pair","reconcile_ids","reconcile_before","prior_pair_operation_ids","p0_operation_ids","inspected_action",
      "build_id","session_generation","event_cursor","continue_from_cursor","has_more_events","wake_reason","resync_required"];
    value={...value,data:{...Object.fromEntries(head.filter(k=>Object.hasOwn(d,k)).map(k=>[k,d[k]])),...d}};
  }
  if (typeof value.revision === "number") value = { ...value, state_revision: value.revision };
  value={...frontMatter(value),result_scope};
  return {
    content: [{ type: "text", text: JSON.stringify(value) }],
    structuredContent: value,
    ...(isError ? { isError: true } : {})
  };
}

type Requests = Pick<PipeClient, "request">;

// Country IDs include generation bits. Never infer player ownership or an
// exact-name match from a page's position, a name key or the first hit.
async function namedEmpire(client:Requests,sessionId:string,name:string,signal:AbortSignal){
  const matches:Record<string,unknown>[]=[];
  let generation:unknown,offset=0,first:Response|undefined;
  const deadline=performance.now()+4000;
  const visible=(s:string)=>String(cleanText(s,true)).normalize("NFC").trim();
  const expected=visible(name);
  for(let i=0;i<64&&performance.now()<deadline;i++){
    const reply=await client.request("list_empires",{sessionId,signal,deadline,changesState:false,parameters:{offset,limit:100}});
    if(reply.status!=="ok")return reply;
    const d=reply.data;
    first??=reply;
    generation??=d.session_generation;
    if(reply.session_id!==sessionId||reply.player_id!==first.player_id||d.build_id!==buildId||
       !generation||d.session_generation!==generation||multiplayer(reply)!==multiplayer(first))
      throw new PipeError("session_changed","Empire roster changed during name lookup.");
    if(!expected||d.available!==true||!Array.isArray(d.empires)||d.offset!==offset)
      throw new PipeError("unavailable_action","Empire roster not readable.");
    for(const row of d.empires){
      if(typeof row?.name!=="string"||visible(row.name)!==expected)continue;
      const {country_id,name,exists,country_type,controller_type,is_human_controlled,human_controller_count,
        founder_species_name,government_type,authority,can_observe,p0_candidate,p0_candidate_reason}=row;
      matches.push({country_id,name,exists,country_type,controller_type,is_human_controlled,human_controller_count,
        founder_species_name,government_type,authority,can_observe,p0_candidate,p0_candidate_reason});
    }
    if(d.next_offset===null){
      const unique=matches.length===1;
      const ai=unique&&matches[0].exists===true&&matches[0].controller_type==="ai"&&
        matches[0].is_human_controlled===false&&matches[0].human_controller_count===0&&
        (multiplayer(reply)?matches[0].p0_candidate===true:matches[0].can_observe===true);
      return {...reply,data:{build_id:d.build_id,session_generation:generation,empire_name:name,
        is_multiplayer:multiplayer(reply),match_count:matches.length,unique,ai_candidate:ai,
        readback_complete:true,pages:i+1,empires:matches.slice(0,8),more_matches:matches.length>8,
        control_granted:false,hint:!unique?"未匹配或重名，核实可见信息后再选择。":
          !ai?"目标不可用，请重新核实。":"仅匹配名单，接管前须核对 AI 身份、独立性与当局授权。"}};
    }
    if(typeof d.next_offset!=="number"||!Number.isSafeInteger(d.next_offset)||d.next_offset<=offset||d.next_offset>0x100000)
      throw new PipeError("unavailable_action","Empire roster cursor invalid.");
    offset=d.next_offset;
  }
  throw new PipeError("unavailable_action","Name scan incomplete. Page the roster manually before any authorization.");
}

async function executeBatch(client: Requests, args: z.infer<typeof batchInput>,
  signal: AbortSignal): Promise<CallToolResult> {
  const results: { method: typeof batchMethods[number]; reply: Response }[] = [];
  const denied:{index:number;method:string;status:string;reason?:string}[]=[];
  // Each read can run on a different frame. Keep each reply's own revision and game date.
  let bytes = 0;
  const stopped = (index: number, status: string, message?: string) => toolResult({
    status: "batch_stopped", results, next_index: index, reason: { status, message },
    ...(denied.length?{denied}:{}), independent_reads:args.queries.slice(index+1).map(q=>q.method)
  }, true);
  for (const [index, { method, brief, ...parameters }] of args.queries.entries()) {
    let requestParameters: Record<string, unknown> = parameters;
    if(parameters.area!==undefined&&method!=="get_research"||
       parameters.operation_id!==undefined&&method!=="get_control_state")
      return stopped(index,"invalid_request","area is for get_research. operation_id is for get_control_state.");
    if(method==="get_planet_build_options"){
      const parsed=batchConstruction.safeParse(parameters);
      if(!parsed.success)return stopped(index,"invalid_request","Check planet_id and construction filters.");
      const error=constructionSelectorError(parsed.data);
      if(error)return stopped(index,"invalid_request",error);
      requestParameters={offset:0,limit:2,...parsed.data};
    }else if(Object.keys(parameters).some(key=>Object.hasOwn(constructionReadFields,key))){
      return stopped(index,"invalid_request","Construction filters require get_planet_build_options.");
    }else if (method === "get_colonization_options" || method === "get_colony_ship_build_options") {
      const parsed = colonyQueries[method].safeParse(parameters);
      if (!parsed.success) return stopped(index, "invalid_request", "Check the colonization filters and use a page size of 1 to 32.");
      requestParameters = parsed.data;
    } else if (parameters.planet_id !== undefined || parameters.starbase_id !== undefined ||
        parameters.design_id !== undefined || parameters.species_id !== undefined) {
      return stopped(index, "invalid_request", "These colonization filters do not apply to this query.");
    }
    if ((method !== "get_fleets" && parameters.role !== undefined) ||
        (method !== "get_wars" && parameters.war_id !== undefined) ||
        (method !== "get_star_systems" && (parameters.only_unsurveyed !== undefined ||
          parameters.max_distance_from_capital !== undefined || parameters.constructor_fleet_id !== undefined))) {
      return stopped(index, "invalid_request", "These filters do not apply to this query.");
    }
    if (["get_status","get_wars","get_identity","get_research_control_state","get_construction_control_state","get_control_state"].includes(method) &&
        Object.keys(parameters).some(k=>k!=="operation_id" && !(method==="get_wars"&&k==="war_id"))) {
      return stopped(index, "invalid_request", "This query takes no pagination parameters.");
    }
    let reply: Response;
    try {
      const read={sessionId:args.session_id,playerId:args.player_id,parameters:requestParameters,signal};
      reply = parameters.area!==undefined&&args.player_id!=="p0-"+args.session_id?
        await readL2(client,method,read):await client.request(method,read);
    } catch (error) {
      if (error instanceof PipeError && error.status!=="multiplayer_unsupported") return stopped(index, error.status, error.message);
      throw error;
    }
    if (reply.status !== "ok") {
      const message = typeof reply.data.message === "string" ? reply.data.message : undefined;
      // Never retry with another identity. An unavailable individual read
      // does not revoke its siblings; any scope or transport failure does.
      if(["unavailable_action","permission_denied","unsupported_method","not_authorized"].includes(reply.status)&&
          reply.session_id===args.session_id&&(reply.player_id===args.player_id||
            (args.player_id==="p0-"+args.session_id&&reply.player_id==="paired-read-"+args.session_id&&
             (reply.data.p0 as {player_id?:string}|undefined)?.player_id===args.player_id))&&
          (args.country_id===undefined||reply.country_id===args.country_id)){
        denied.push({index,method,status:reply.status,
          reason:typeof reply.data.reason==="string"?reply.data.reason.slice(0,64):undefined});
        continue;
      }
      return stopped(index, reply.status, message);
    }
    reply=pageReply(method,reply,requestParameters);
    if((brief??args.brief)===true&&!args.p0&&!args.player_id.startsWith("p0-")&&!args.player_id.startsWith("paired-read-"))
      reply=briefRead(method,reply);
    const n=Buffer.byteLength(JSON.stringify({method,reply}),"utf8")+1;
    if (bytes+n > READ_BUDGET-1024-denied.length*256) {
      // Never discard a successful prefix or silently skip a large page.
      if(results.length) return toolResult({status:"ok",results,next_index:index,has_more:true,
        partial:true,reason:"batch_budget",...(denied.length?{denied}:{})});
      return stopped(index,"single_query_exceeds_budget","Request this read separately with a smaller page or an exact ID.");
    }
    bytes+=n;
    results.push({ method, reply });
  }
  if(denied.length)return toolResult({status:results.length?"ok":"batch_stopped",results,next_index:null,
    denied,partial:true,reason:"individual_reads_denied"},!results.length);
  return toolResult({ status: "ok", results, next_index: null });
}

async function confirmRelease(client:Requests, reply:Response, signal:AbortSignal, strategyStop=false) {
  // Never issue a second write, even if the caller loses the first response.
  const release:Record<string,unknown>={confirmed:false};
  reply.data.release_readback=release;
  if(!reply.session_id || !reply.player_id || reply.country_id==null) return;
  const deadline=performance.now()+8500;
  const read=async(method:string)=>{
    const r=await client.request(method,{sessionId:reply.session_id!,playerId:reply.player_id!,signal,deadline});
    if(r.status!=="ok" || r.session_id!==reply.session_id || r.player_id!==reply.player_id ||
      r.country_id!==reply.country_id || !r.data.session_generation ||
      String(r.data.session_generation)!==String(reply.data.session_generation))
      throw new PipeError("release_unconfirmed","Release readback unavailable or identity changed.");
    return r.data;
  };
  try {
    const control=await read("get_control_state");
    release.mode=control.mode;
    if(Array.isArray(control.operations)){
      // Match Operations::terminal. Interrupted work and a concluded war
      // are terminal even when the requested effect was not confirmed.
      const terminal=new Set(["completed","failed","rejected","cancelled","expired","response_confirmed","effect_observed","war_ended","interrupted"]);
      release.unresolved_operations=control.operations.filter(op=>op&&typeof op==="object"&&
        !terminal.has(op.operation_phase)).map(({operation_id,operation_phase,method})=>({operation_id,operation_phase,method}));
      release.all_orders_visible=control.more_operations===false&&control.operation_count===control.operations.length;
      if(control.more_operations===true&&Array.isArray(control.unresolved_operations)&&
         typeof control.unresolved_count==="number"&&Number.isSafeInteger(control.unresolved_count)&&
         control.unresolved_count>=control.unresolved_operations.length&&
         typeof control.operation_count==="number"&&control.unresolved_count<=control.operation_count&&
         control.unresolved_operations.every(x=>x&&typeof x.operation_id==="string"&&typeof x.method==="string"&&
           typeof x.operation_phase==="string"&&!terminal.has(x.operation_phase))&&
         new Set(control.unresolved_operations.map(x=>x.operation_id)).size===control.unresolved_operations.length&&
         (release.unresolved_operations as {operation_id:string}[]).every(x=>
           (control.unresolved_operations as {operation_id:string}[]).some(y=>y.operation_id===x.operation_id))){
        release.unresolved_operations=control.unresolved_operations;
        release.unresolved_count=control.unresolved_count;
        release.all_unresolved_visible=control.unresolved_count===control.unresolved_operations.length;
      }else if(release.all_orders_visible)release.all_unresolved_visible=true;
    }
    const holds=["research_hold","construction_hold","exploration_hold","expansion_hold","colonization_hold","colonizer_build_hold"];
    const native=!(typeof control.full_strategy==="object"&&control.full_strategy!==null&&"active" in control.full_strategy&&control.full_strategy.active===true)&&["army_recruitment","army_transport","army_combat","event_resolution"].every(k=>control[k]!==true) && control.diplomacy!==true && control.military!==true && control.ship_construction!==true && control.special_expansion_hold!==true && control.bound===true && control.mode==="native" && holds.every(k=>control[k]===false) &&
      control.object_overrides===false && control.active_fleet_count===0 && control.native_ai_suppressed===false &&
      Array.isArray(control.fleet_assignments) && !control.fleet_assignments.length &&
      Array.isArray(control.managed_actions) && !control.managed_actions.length;
    release.empire_and_fleets=native;
    const research=await read("get_research_control_state");
    const areas=research.areas as Record<string,{control_mode?:string}>|undefined;
    release.research=["physics","society","engineering"].every(k=>areas?.[k]?.control_mode==="native");
    const construction=await read("get_construction_control_state");
    release.construction=construction.mode==="native" && construction.colonies_readable===true &&
      Array.isArray(construction.planets) && construction.planets.every(p=>p?.mode==="native");
    release.confirmed=native && release.research && release.construction;
    if(release.confirmed&&(strategyStop||control.full_strategy)){
      const s=(control.full_strategy??{}) as Record<string,unknown>;
      release.confirmed=s.active===false&&s.owner==="native"&&s.new_orders_allowed_by_strategy===false&&
        s.country_id===reply.country_id&&!s.fault&&
        ((!strategyStop&&s.generation===0)||String(s.generation)===String(reply.data.session_generation));
    }
  } catch(e) {
    release.error=e instanceof PipeError?e.status:"readback_failed";
  }
  if(!release.confirmed) release.hint="控制交还未确认，请核对原战局。不得跨档重试。";
}

function failedTool(error: unknown, settings: Settings): CallToolResult {
  if (error instanceof PipeError) {
    const normal = error.status === "game_not_running" || error.status === "pipe_not_available";
    if (settings.logEnabled && !normal && error.status !== "cancelled") {
      console.error(`stellaris-ai-player: ${error.status} (${error.message})`);
    }
    return toolResult({ status: error.status, data: { message: error.message, mp_supported:false, writes_allowed:false,
      ...(error instanceof WritePreflightError?{reason:error.reason,submitted:false,stage:"before_dispatch",
        next:{method:"get_session",params:{brief:true}}}:{}),
      ...(error.status==="multiplayer_unsupported"?{is_multiplayer:true,requires_confirmation:true}:{}),
      ...(error.status==="outcome_unknown"?{do_not_retry:true}:{}) } }, !normal);
  }
  if (error instanceof Error && error.name === "AbortError") {
    return toolResult({ status: "cancelled", data: { message: "The MCP request was cancelled." } }, true);
  }
  if (settings.logEnabled) console.error(`stellaris-ai-player: ${String(error)}`);
  return toolResult({ status: "mcp_internal_error", data: { message: "The local MCP request failed." } }, true);
}

const waitToken = z.string().min(1).max(96).describe("Copy wait_token from the latest L0 next_wait after reading its page.");
const waitTimeout = z.number().int().min(100).max(60000).optional().describe("Wait budget, default 45000 ms. Use the returned value to drain a backlog promptly.");
const waitGameDate = z.string().regex(/^\d{4,6}\.(0[1-9]|1[0-2])\.(0[1-9]|[12]\d|30)$/u).optional()
  .describe("Optional observation-only game-date deadline YYYY.MM.DD. Never changes pause, speed or orders and is not stored in wait_token. Pass it again on a continuation.");
const waitPosition={
  wait_token:waitToken.optional(),
  level:z.literal("L0").optional(),
  ...context,
  since_revision:revision.optional(),
  event_cursor:revision.optional(),
  timeout_ms:waitTimeout,
  until_game_date:waitGameDate
};
// Publish the full field definitions once. Validate an echoed continuation
// against exactly the same schema, without duplicating every threshold and
// domain in every tool discovery response.
const continuationInput=z.object({...waitPosition,watch:waitWatch.optional(),view:responseView}).strict();
const echoedWait=z.record(z.unknown()).transform((v,ctx)=>{
  const parsed=continuationInput.safeParse(v);
  if(parsed.success)return parsed.data;
  for(const issue of parsed.error.issues)ctx.addIssue(issue);
  return z.NEVER;
}).describe("Copy next_wait unchanged. Same wait_token or scoped pair, timeout_ms, until_game_date and watch as above.");
const waitInput = z.object({
  ...waitPosition,
  next_wait:echoedWait.optional(),
  watch:waitWatch.optional().describe("OR. Journal objects use IDs, source, type or keys. Thresholds with resource_key use stockpile, stockpile_max, stockpile_remaining, stockpile_ratio (1=full), capped, storage_limited or monthly_net, monthly_income, monthly_expense. Others use game_speed, is_paused, at_war, population, empire_size, owned_colony_count, naval_capacity_used, naval_capacity.used/.capacity/.remaining/.over_capacity or starbase_capacity.used/.capacity/.remaining. Boolean eq or changed. changed omits value and compares successive readings. rearm resets once.")
}).strict();

function quietContinuation<T extends {status:string;data:Record<string,unknown>;revision?:number}>(r:T):T{
  const d=r.data;
  if(r.status!=="ok"||d.level!=="L0"||d.wake_reason!=="timeout"||d.has_more_events!==false||
     !Array.isArray(d.events)||d.events.length||d.resync||d.resync_required||d.history_gap||
     d.response_retry||!d.next_wait||d.stop_requested||d.requires_confirmation||d.aggregated_count)return r;
  // Only omit redundant delivery instrumentation on a quiet compact turn.
  // The full ledger (and the full tools mode) retains the original receipt.
  const {qualified_request_ms,first_return_ms,model_delivery_ms,wait_budget_ms,quiet,
    observed_event_cursor,observed_revision,duplicates_filtered,aggregated_count,...data}=d;
  if(observed_event_cursor!==d.event_cursor)data.observed_event_cursor=observed_event_cursor;
  if(duplicates_filtered)data.duplicates_filtered=duplicates_filtered;
  if(r.revision!==observed_revision)data.observed_revision=observed_revision;
  if(d.is_paused!==true&&!d.deadline)data.hint="无新事件，按 next_wait 续等。";
  return {...r,data};
}

// Never turn a short caller request into a longer blocking operation.
export function pausedContinuation<T extends {status:string;revision?:number;session_id?:string|null;player_id?:string|null;data:Record<string,unknown>}>(r:T):T{
  const d=r.data;
  if(r.status!=="ok"||!r.session_id||!r.player_id||!r.player_id.startsWith("observer-")||
     d.level!=="L0"||d.is_paused!==true||d.wake_reason!=="timeout"||d.has_more_events!==false||
     d.resync_required||d.requires_confirmation||d.history_gap||d.stop_requested||d.response_incomplete||
     !Array.isArray(d.events)||d.events.length||!Number.isSafeInteger(r.revision)||
     !Number.isSafeInteger(d.continue_from_cursor))return r;
  return {...r,data:{...d,next_wait:d.next_wait??{level:"L0",session_id:r.session_id,player_id:r.player_id,
    since_revision:r.revision,event_cursor:d.continue_from_cursor,timeout_ms:45000},
    hint:"游戏暂停且无新决策。等待走时的订单无需轮询。除非用户叫停或授权变化，下轮用 next_wait 原样长等一次，恢复时会提前唤醒。不要重查 session 或重复下单。"}};
}

export function registerTools(publicServer: McpServer, bridge: PipeClient, settings: Settings, lite = new LiteRuntime(settings),
    readOnly?:(name:string)=>void,hostAdmin=false) {
  const layer=modelLayer(publicServer,settings.toolMode==="full",readOnly);
  const server=playerTools(layer.target,settings.toolMode==="full",()=>lite.readVersion,bridge.continuity?.orderDirectory);
  let activeWaits = 0;
  const constructionNames = new Set(["get_planet_build_options", "queue_construction", "set_construction_mode",
    "release_construction_control", "get_construction_control_state"]);
  const registrations = nativeTools.flatMap(tool => {
    const prefixed = { name: `ai_player_${tool.method}`, tool };
    return constructionNames.has(tool.method) ? [prefixed, { name: tool.method, tool }] : [prefixed];
  });
  const diagnostics = new Set(["get_session","get_capabilities","get_connection"]);
  const inventory = [
    ...registrations.map(({name,tool})=>({name,method:tool.method,changes_state:!!tool.changesState})),
    {name:"ai_player_submit_orders",method:"submit_orders",changes_state:true},
    ...["execute_batch","get_events","wait_for_update"].map(method=>({name:"ai_player_"+method,method,changes_state:false}))
  ].map(entry=>({...entry,alias_of:entry.name.startsWith("ai_player_")?null:"ai_player_"+entry.method,
    mp_supported:false,diagnostic_only:diagnostics.has(entry.method)}));
  const catalog = {mcp_server_version:"1.0.0-"+buildId,mcp_milestone:"M5.6",mcp_build_id:buildId,mp_supported:false,mcp_tool_count:inventory.length,mcp_tools:inventory};
  const p0=new P0(bridge,lite,settings.toolMode==="full");
  function soloNext(r:{status:string;session_id?:string|null;player_id?:string|null;country_id?:number|null;data:Record<string,unknown>}){
    if(r.status!=="ok"||!r.session_id||!r.player_id||r.country_id==null||r.data.build_id!==buildId||
       r.data.is_multiplayer===true||r.data.p0)return;
    const c=(r.data.control_readback??r.data) as Record<string,unknown>;
    const strategy=c.full_strategy as Record<string,unknown>|undefined;
    if(!strategy||strategy.country_id!==r.country_id)return;
    const stop=bridge.continuity?.handback(r.session_id,r.player_id);
    if(strategy.active!==true&&!stop)return;
    const scope={session_id:r.session_id,player_id:r.player_id};
    const full=settings.toolMode==="full";
    const query=stop?.sent===true;
    const state=stop?(strategy.active===true?"stop_requested":"native_readback"):
      r.data.writes_allowed===false||strategy.fault||r.data.resync_required?"readback_required":"held";
    const held=state==="held";
    const decision=held&&(c.empire_decision_pending===true||r.data.empire_decision_pending===true);
    const paused=held&&!decision&&(r.data.is_paused===true||c.is_paused===true);
    const wait=held&&!decision&&bridge.continuity?.ready&&lite.waitReady?
      bridge.continuity.soloStart(r.session_id,r.player_id):undefined;
    if(wait)r.data.next_wait=wait;
    const pending=Array.isArray(c.unresolved_operations)?c.unresolved_operations:[];
    const receipt=pending.find(x=>typeof x?.operation_id==="string");
    const lookup={...scope,...(full?{}:{op:"state"})};
    const released=stop?.confirmed===true&&(r.data.release_readback as {confirmed?:boolean}|undefined)?.confirmed===true&&
      strategy.active===false&&strategy.owner==="native"&&
      strategy.new_orders_allowed_by_strategy===false&&!strategy.fault;
    r.data.goal_next={state,country_id:r.country_id,active:strategy.active,goal_activation:"check_get_goal",
      stop_tool:query?(full?"ai_player_get_control_state":"ai_player_control"):"ai_player_set_empire_control_mode",
      stop_action:query?{...scope,...(full?{}:{op:"state"}),operation_id:stop.id}:
        {...scope,mode:"native",...(stop?{operation_id:stop.id}:{})},
      ...(held?decision?{read_tool:full?"ai_player_get_pending_events":"ai_player_decisions",
        read:{...scope,...(full?{}:{op:"pending"})}}:
        {read_tool:"ai_player_get_status",read:{...scope,attention:true},
         ...(wait?{wait_tool:"ai_player_wait_for_update",wait_field:"next_wait"}:{}),
         ...(paused?{recommended_wait_ms:45000}:{})}:{}),
      ...(receipt?{receipt_tool:full?"ai_player_get_control_state":"ai_player_control",
        receipt:{...lookup,operation_id:receipt.operation_id},unresolved_count:c.unresolved_count}:{}),
      hint:released?"交还已确认。核对在途原号后结束对应 Goal，保持停止，勿重发交还。":
        stop?"已停新增。核验交还与未决订单。":
        decision?"有待选事件。先查看选项并按原 Goal 决策，回读后再继续。叫停优先。":
        state==="readback_required"?"先核对当前世界、授权和原单。状态未恢复时不新增写入。":
        paused?"暂停中可处理待办。未获走时授权则保持暂停，用原游标长等。走时后按原号续查。":
        "控制仍在。只有匹配的 Goal 为 active 且 armed 才可持续经营。宿主 Goal 暂停或中断后请用户在本会话 /goal resume 或明确叫停。"};
  }
  let accepting:{controller:AbortController;session?:string;player?:string;country:unknown}|undefined;
  const busy=()=>toolResult({status:"server_busy",data:{reason:"p0_accept_in_progress",submitted:false}},true);
  // All native tools, aliases, batch pages and handback reads share this
  // guard. Explicit session queries use the writer. Waits have read-only clients.
  const client:Requests={request:async(method,args)=>{
    const epoch=lite.version;
    const ledger=bridge.continuity;
    const sessionId=args.sessionId, playerId=args.playerId;
    const changes=args.changesState===true;
    const empire=changes&&method==="set_empire_control_mode";
    const handback=empire&&args.parameters?.mode==="native"&&Object.keys(args.parameters).length===1;
    const acquiring=empire&&args.parameters?.scope==="full_strategy"&&args.parameters?.mode==="full_control"&&
      args.parameters?.confirm===true;
    let generation=ledger?.stopGeneration;
    const clear=changes&&method==="clear_observation"&&!Object.keys(args.parameters??{}).length;
    const clearStop=clear?ledger?.handback(sessionId,playerId):undefined;
    let clearVerified=false;
    let clearGeneration:string|undefined;
    const askStop=()=>handback&&sessionId&&playerId&&args.operationId?
      ledger?.requestStop(sessionId,playerId,args.operationId):undefined;
    let stop=askStop();
    if(stop)lite.stopListening();
    let saved=true;
    const guard=()=>{
      lite.assertCurrent(epoch);
      if(!changes||!ledger)return;
      if(handback){
        if(stop&&sessionId&&playerId){
          if(ledger.handback(sessionId,playerId)!==stop||stop.sent)
            throw new PipeError("handback_in_progress","Query the original handback.");
          saved=ledger.markHandback(sessionId,playerId,stop.id);
        }
        return;
      }
      const veto=ledger.handback(sessionId,playerId);
      if(generation!==ledger.stopGeneration || (clear&&veto!==clearStop) ||
         (veto&&!(acquiring&&veto.confirmed)&&!(clearVerified&&ledger.ready&&veto.confirmed)))
        throw new PipeError("stop_requested","Business stopped before submission. Check the original release.");
    };
    // Only a session-scoped, player-free roster is a candidate MP read.
    const roster=method==="list_empires"&&!!args.sessionId&&!args.playerId;
    const paired=!args.changesState&&!!args.sessionId&&args.playerId==="paired-read-"+args.sessionId&&
      ["get_status","get_events","get_wars","get_armies","get_fleets","get_economy","get_species","get_research","get_planets",
       "get_government","get_traditions","get_leaders","get_diplomacy","get_galaxy","get_expansion","get_situations","get_control_state","get_planet_build_options","get_ship_designs","validate_ship_design","get_colonies","get_star_systems",
        "get_army_recruit_options","get_invasion_options","get_ship_design_options","get_colonization_options","get_colony_ship_build_options","get_military_ship_build_options","get_special_expansion_options","get_diplomatic_actions","get_diplomatic_offers","get_claim","get_war_options","get_military_action"].includes(method);
    const diagnostic=diagnostics.has(method)||roster||paired;
    if(!diagnostic) lite.assertCurrent(epoch);
    try {
      if(args.changesState) {
        const preflight=()=>bridge.request("get_session",{signal:args.signal,parameters:{},changesState:false,
          beforeSend:()=>lite.assertCurrent(epoch)});
        const session=await preflight();
        // Continuity.accept(get_session) compares the live writer's session,
        // generation, observer and empire with the existing binding.
        lite.authorize(session,method,args,epoch,clear&&ledger?.ready===true);
        if(method==="observe_empire"&&ledger&&generation===ledger.stopGeneration&&
           ledger.refreshForObservation(session,args.parameters?.country_id)){
          generation=ledger.stopGeneration;
          const resumed=await preflight();
          lite.authorize(resumed,method,args,epoch);
          if(resumed.player_id!==session.player_id||resumed.country_id!==session.country_id||
             resumed.data.session_generation!==session.data.session_generation||
             resumed.data.writes_allowed!==true||!ledger.ready)
            throw new PipeError("not_bound","The current AI writer is still connected or the saved observer could not resume. Check the current session before binding.");
        }
        if(clear){
          const c=session.data.control_readback as Record<string,unknown>|undefined;
          const s=c?.full_strategy as Record<string,unknown>|undefined;
          if(s?.active===true)throw new PipeError("stop_requested","Release full strategy before clearing this observer.");
          if(session.data.build_id===buildId&&session.data.is_multiplayer===false&&session.data.writes_allowed===true&&
             session.data.is_human_controlled===false&&session.player_id===playerId&&session.session_id===sessionId)
            clearGeneration=String(session.data.session_generation);
          // Continuity.accept(get_session) sets ready only on an exact match
          // of the persisted world generation, empire and observer. The DLL
          // lists that player's newest operation first. Older native orders
          // can finish independently after a confirmed handback.
          const latest=Array.isArray(session.data.operations)?session.data.operations[0]:undefined;
          if(clearStop){
            clearVerified=!!ledger?.ready&&clearStop.sent&&clearStop.confirmed&&
              session.data.build_id===buildId&&session.data.is_multiplayer===false&&
              session.data.is_human_controlled===false&&session.data.writes_allowed===true&&
              c?.mode==="native"&&c.native_ai_suppressed===false&&c.object_overrides===false&&
              Array.isArray(c.managed_actions)&&c.managed_actions.length===0&&
              s?.active===false&&s.new_orders_allowed_by_strategy===false&&s.fault===null&&
              s.owner==="native"&&s.country_id===session.country_id&&String(s.generation)===String(session.data.session_generation)&&
              latest?.operation_id===clearStop.id&&latest.method==="set_empire_control_mode"&&
              latest.operation_phase==="completed"&&latest.operation_confirmed===true&&latest.readback_confirmed===true;
            if(!clearVerified)throw new PipeError("stop_requested","Check the original release and matching native control before clearing.");
          }
        }
        if(method==="set_domain_control"&&args.parameters?.action!==undefined){
          const strategy=(session.data.control_readback as {full_strategy?:Record<string,unknown>}|undefined)?.full_strategy;
          if(session.data.build_id!==buildId||strategy?.active!==true||strategy.country_id!==session.country_id||
             strategy.new_orders_allowed_by_strategy!==true||session.data.writes_allowed!==true)
            throw new PipeError("unavailable_action","An explicit active SP full strategy hold for this empire is required.");
        }
        stop??=askStop();
        if(stop&&sessionId&&playerId){
          // Duplicate stops, including stops from a restarted MCP, only
          // read the original ledger entry and independently verify control.
          if(stop.sent){
            const readback=await bridge.request("get_control_state",{signal:args.signal,sessionId,playerId,
              parameters:{operation_id:stop.id},changesState:false,beforeSend:()=>lite.assertCurrent(epoch)});
            lite.assertCurrent(epoch);
            if(readback.session_id!==sessionId||readback.player_id!==playerId||readback.country_id!==session.country_id||
               String(readback.data.session_generation)!==String(session.data.session_generation))
              throw new PipeError("session_changed","Handback readback changed scope.");
            Object.assign(readback.data,{operation_id:stop.id,readback_only:true,deduplicated:true,do_not_retry:true});
            return readback;
          }
          args={...args,operationId:stop.id};
        }
      }
      const reply=await bridge.request(method,{...args,beforeSend:diagnostic?undefined:guard});
      // Native success intentionally clears the actor and country before
      // returning. Only carry an observed SP mode across this exact unbind.
      if(clear&&clearGeneration&&reply.status==="ok"&&reply.session_id===sessionId&&reply.player_id===null&&
         reply.country_id===null&&reply.data.bound===false&&reply.data.build_id===buildId&&!multiplayer(reply)&&
         String(reply.data.session_generation)===clearGeneration)reply.data.is_multiplayer=false;
      if(!saved)reply.data.stop_checkpoint_error=true;
      if(acquiring&&sessionId&&playerId&&reply.status==="ok"&&reply.session_id===sessionId&&
         reply.player_id===playerId&&reply.country_id===args.parameters?.country_id&&reply.data.build_id===buildId&&
         reply.data.readback_confirmed===true&&!reply.data.deduplicated&&generation===ledger?.stopGeneration)
        ledger?.beginSegment(sessionId,playerId);
      if(paired && (reply.status!=="ok"||!multiplayer(reply)||reply.session_id!==args.sessionId||reply.player_id!==args.playerId||
         reply.data.experiment!=="paired_read"||reply.data.writes_allowed!==false||reply.data.build_id!==buildId))
        throw new PipeError("multiplayer_unsupported","Paired scope unavailable.");
      if(multiplayer(reply)){
        lite.invalidate(true);
        if(roster && (reply.session_id!==args.sessionId||reply.data.build_id!==buildId||
          reply.data.experiment!=="session_roster"||reply.data.writes_allowed!==false))
          throw new PipeError("multiplayer_unsupported","Session roster not verified.");
      }
      if(!diagnostic) lite.assertCurrent(epoch);
      if(!changes&&reply.status==="session_changed"&&lite.mismatchedRequest(reply,args)){
        Object.assign(reply.data,{reason:"request_scope_mismatch",native_status:reply.status,writes_allowed:false,
          hint:"只读请求的标识与当前绑定不符。读 session 核对完整标识，保留原绑定与未读事件。"});
        return {...reply,status:"invalid_request"};
      }
      const controlChange=changes&&(empire||method==="observe_empire"||method==="clear_observation"||
        (method==="set_domain_control"&&args.parameters?.action===undefined)||
        ["set_research_mode","set_construction_mode","release_research_control","release_construction_control"].includes(method));
      if(reply.status==="ok"&&controlChange&&method!=="observe_empire"&&method!=="clear_observation")lite.resetReadScope();
      if(["session_changed","game_not_loaded","not_bound"].includes(reply.status) ||
         (method==="clear_observation" && reply.status==="ok")) lite.invalidate();
      if(reply.status==="outcome_unknown") {
        // Check the actual DLL receipt before adding any local fallback ID.
        // Transport failures still freeze the writer in the catch below.
        if(controlChange||!lite.pendingNativeOrder(reply,args))lite.lost();
        else {
          // The DLL explicitly reports submission on this single-player
          // writer. This is neither a dropped connection nor a completion.
          reply.data.same_writer_submission_verified=true;
          reply.data.readback_required=true;
        }
        reply.data.do_not_retry=true;
      }
      if(args.changesState&&args.operationId&&reply.data.build_id===buildId&&reply.data.operation_id==null)
        reply.data.operation_id=args.operationId;
      return reply;
    } catch(error) {
      if(error instanceof PipeError && error.status==="multiplayer_unsupported") lite.invalidate(true);
      else if(!(error instanceof PipeError) || ["invalid_pipe_response","outcome_unknown","pipe_connection_lost",
        "pipe_not_available","pipe_connect_failed","pipe_connect_timeout","request_timeout"].includes(error.status)) {
        if(lite.version===epoch) lite.lost();
      }
      throw error;
    }
  }};
  const briefMethods=new Set(["get_session","get_capabilities","get_status","get_control_state","get_identity","get_research","get_research_control_state","get_planet_build_options","get_construction_control_state","get_colonies"]);
  const schema=(tool:ToolDefinition)=>{
    let base=p0Input(tool.method,tool.changesState?tool.input.extend({operation_id:buildToken}):tool.input,buildToken);
    // Some clients reuse affirmative commit from the preceding order. These
    // two methods have no commit flag on the wire. Never accept a negative
    // commit, or treat it as a substitute for any actual confirmation.
    if(tool.method==="order_military_action"||tool.method==="propose_diplomatic_action")
      base=base.extend({commit:z.literal(true).optional()});
    if(tool.method==="get_leaders")base=base.extend({
      available_only:z.boolean().optional().describe("On roster pages keep only candidates with a positive native hire check. Current leaders remain visible.")});
    if(tool.method==="get_planets")base=base.extend({detail:z.literal(true).optional()
      .describe("A single owned colony's management view. Use section to select a tab.")});
    return briefMethods.has(tool.method)?base.extend({brief:z.boolean().optional()
      .describe("Legacy summary when available.")}):base;
  };
  async function invoke(tool:ToolDefinition,args:ToolArguments,signal:AbortSignal,world?:string,approvedReplacement?:boolean,requireBusy=false,context?:PlayerReadContext):Promise<CallToolResult>{
    const inspectRead=context?.inspectRead??false;
      // A simultaneous top-level session probe invalidates Lite's epoch.
      // Only validated recipe subcalls have an internal world fence.
      // Normalize the explicit new-ID alias before fingerprinting the draft.
      // Never interpret an unversioned replacement as a copy.
      if((tool.method==="validate_ship_design" || tool.method==="create_ship_design") &&
         args.revision_mode==="save_as_new_design" && args.hull_key===undefined && args.expected_version===undefined){
        args={...args};delete args.revision_mode;
      }
      const explicitStop=tool.method==="release_construction_control"&&args.p0===true&&args.confirm===true&&args.scope==="full_strategy";
      if(accepting&&world===undefined&&!(explicitStop&&args.session_id===accepting.session&&
        args.player_id===accepting.player&&args.country_id===accepting.country))return busy();
      if(args.player_id&&args.player_id===args.session_id)
        return toolResult({status:"invalid_request",data:{reason:"player_id_equals_session_id",submitted:false,
          hint:"不要把 session_id 填入 player_id。查 session(brief=true)，逐字复制当前绑定的 player_id，单人以 observer- 开头。核对本局和目标后才可下单。不要为纠正参数而重新绑定。"}},true);
      if((tool.method==="propose_diplomatic_action"||tool.method==="order_military_action")&&args.commit===true){
        args={...args};delete args.commit;
      }
      // Zero is the native empty source post, not an object ID. A holder
      // and any explicit source ID still require the usual paired fields.
      if(tool.method==="set_domain_control"&&args.previous_location_type===0&&args.previous_location_id===undefined&&
          ["assign_governor","assign_general","assign_council"].includes(String(args.action))){
        args={...args};delete args.previous_location_type;
      }
      const rosterAssignments=tool.method==="get_leaders"&&args.assignments===true&&args.leader_id==null;
      const availableHires=tool.method==="get_leaders"&&args.available_only===true;
      if(tool.method==="get_leaders"&&(args.available_only!==undefined||rosterAssignments)){
        if(availableHires&&args.leader_id!==undefined)
          return toolResult({status:"invalid_request",data:{reason:"available_only_requires_recruitment_pool",
            hint:"Omit leader_id to filter the hiring pool. Use assignments=true with a hired leader for individual posts."}},true);
        args={...args};delete args.available_only;
        if(rosterAssignments)delete args.assignments;
        if(availableHires||rosterAssignments)args.check_choices=true;
      }
      if(tool.method==="get_status"&&args.attention===true&&Number(args.limit)>48)args={...args,limit:48};
      if(tool.method==="get_diplomatic_actions"){
        // The native action page always includes validity. Preserve the
        // underlying cursor for larger requested page sizes.
        args={...args};delete args.check_choices;
        if(Number(args.limit)>32)args.limit=32;
      }
      if(tool.method==="get_planets"&&args.detail===true){
        if((args.planet_id===undefined)===(args.colony_id===undefined))
          return toolResult({status:"invalid_request",data:{reason:"colony_detail_requires_one_colony_or_planet_id"}},true);
        args={...args,management:true};delete args.detail;
      }
      // A redundant paired confirmation is common on SP diplomacy and fleet
      // actions, including ones with no commit field. The action's own commit,
      // replacement and cancellation checks still apply on the native route.
      if(missionMethods.has(tool.method)&&tool.method!=="set_domain_control"&&args.p0!==true&&
         args.confirm===true&&args.player_id?.startsWith("observer-")&&
         args.session_id?.startsWith("sp-")&&typeof args.operation_id==="string"){
        args={...args};delete args.confirm;
      }
      // Both routes send ordinary construction without the edit-only flag.
      // Normalize before P0 validation and order identity checks. P0 still
      // requires its own confirm and operation_id.
      if(tool.method==="queue_construction"&&args.commit===true&&args.building_id===undefined&&
         (args.construction_type==="district"||args.construction_type==="building"||
          (args.p0!==true&&args.construction_type==="clear_deposit_blocker"))){
        args={...args};delete args.commit;
      }
      if(tool.method==="order_survey"&&args.automation_options!==undefined){
        const selected=args.automation_options;
        const ordered=automationOptions.filter(key=>Array.isArray(selected)&&selected.includes(key));
        if(args.action!=="auto_survey"||!Array.isArray(selected)||!ordered.length||ordered.length!==selected.length)
          return toolResult({status:"invalid_request",data:{reason:"distinct_auto_survey_options_required",submitted:false}},true);
        args={...args,automation_options:ordered};
        if(ordered.length===1&&ordered[0]==="survey")delete args.automation_options;
      }
      if(tool.method==="order_survey"&&(args.action==="research_anomaly"||args.action==="auto_survey")||
         tool.method==="order_fleet_move"&&args.action==="cancel"){
        // The legacy direction order advertises two false defaults. Remove
        // only those no-ops so the receiver can distinguish explicit modes.
        args={...args};
        if(args.append_queue===false)delete args.append_queue;
        if(args.replace_current===false)delete args.replace_current;
      }
      if(tool.method==="get_event_details"||tool.method==="resolve_event"){
        const rift=args.astral_rift_id!==undefined,site=args.site_id!==undefined||rift,spy=args.spy_operation_id!==undefined;
        if(rift&&args.site_id!==undefined)return toolResult({status:"invalid_request",data:{reason:"choose_site_or_astral_rift",submitted:false}},true);
        if(spy!==(args.network_id!==undefined)||Number(site)+Number(spy)+Number(args.event_token!==undefined)!==1)
          return toolResult({status:"invalid_request",data:{reason:"choose_event_token_or_site_or_spy_operation",submitted:false}},true);
        if(tool.method==="resolve_event"){
          const stage=spy?args.spy_stage:args.site_stage;
          if((!spy&&args.spy_stage!==undefined)||(!site&&args.site_stage!==undefined)||
             ((site||spy)&&args.p0===true?(!stage||(stage==="select")!==(args.archive_operation_id!==undefined)):
              stage!==undefined||args.archive_operation_id!==undefined||(site||spy)&&args.player_id?.startsWith("p0-")))
            return toolResult({status:"invalid_request",data:{reason:spy?"invalid_paired_spy_event_fields":"invalid_paired_site_event_fields",submitted:false}},true);
        }
      }
      if(tool.method==="order_build_special_expansion"){
        const cancel=args.action==="cancel";
        const upgrade=args.action==="upgrade";
        const dismantle=args.action==="dismantle"||args.action==="abort_dismantle";
        const wrong=dismantle?args.megastructure_id===undefined||args.commit!==true||args.append_queue||args.replace_current||
          [args.fleet_id,args.native_order_id,args.target_system_id,args.type,args.toward_system_id,args.planet_id].some(v=>v!==undefined):
          upgrade?args.megastructure_id===undefined||args.type===undefined||args.commit!==true||args.append_queue||args.replace_current||
          [args.fleet_id,args.native_order_id,args.target_system_id,args.toward_system_id,args.planet_id].some(v=>v!==undefined):
          cancel ? args.fleet_id===undefined||args.native_order_id===undefined||args.commit!==true||args.append_queue||args.replace_current||
          [args.megastructure_id,args.target_system_id,args.type,args.toward_system_id,args.planet_id].some(v=>v!==undefined)
          : args.megastructure_id!==undefined||args.native_order_id!==undefined||[args.fleet_id,args.target_system_id,args.type].some(v=>v===undefined)||
            (args.toward_system_id===undefined)===(args.planet_id===undefined);
        if(wrong)return toolResult({status:"invalid_request",data:{submitted:false,reason:dismantle?"megastructure_dismantle_fields_mismatch":upgrade?"megastructure_upgrade_fields_mismatch":
          cancel?"special_cancel_fields_mismatch":"special_site_fields_required"}},true);
        args={...args};
        if(cancel||upgrade||dismantle){delete args.append_queue;delete args.replace_current;}
        else delete args.commit;
      }
      if(tool.method==="get_special_expansion_options"&&args.megastructure_id!==undefined){
        if(args.append_queue||args.replace_current||args.menu_only||
          [args.fleet_id,args.ship_id,args.target_system_id,args.planet_id,args.toward_system_id,args.station_type,args.site_offset,args.site_limit].some(v=>v!==undefined))
          return toolResult({status:"invalid_request",data:{reason:"megastructure_upgrade_query_fields_mismatch"}},true);
        args={...args};delete args.append_queue;delete args.replace_current;delete args.menu_only;
      }
      if(tool.method==="get_special_expansion_options"){
        if(args.menu_only===false){args={...args};delete args.menu_only;}
        if(args.menu_only===true&&Number(args.site_offset??0)===0){
          args={...args};delete args.site_limit;delete args.site_offset;
        }
        if(args.menu_only===true&&(args.fleet_id===undefined&&args.ship_id===undefined||args.append_queue||args.replace_current||
          [args.target_system_id,args.planet_id,args.toward_system_id,args.station_type,args.site_offset,args.site_limit].some(v=>v!==undefined)))
          return toolResult({status:"invalid_request",data:{reason:"builder_menu_needs_fleet_or_ship_without_target_or_site_page",hint:"menu_only=true takes fleet_id or ship_id. Omit site_limit, site_offset and target filters until selecting a site."}},true);
        if(args.station_type!==undefined&&(args.type!==undefined||args.toward_system_id!==undefined))
          return toolResult({status:"invalid_request",data:{reason:"orbital_station_uses_planet_and_station_type"}},true);
      }
      if(tool.method==="order_build_outpost"&&(args.planet_id===undefined)!==(args.station_type===undefined))
        return toolResult({status:"invalid_request",data:{submitted:false,reason:"station_type_and_planet_required_together",hint:"Use frontier special station_type=all to find orbital sites."}},true);
      if(tool.method==="get_economy"&&(args.breakdown===true?
        args.market===true||args.resource_key===undefined||Number(args.limit)>32:args.period!==undefined))
        return toolResult({status:"invalid_request",data:{reason:"choose_breakdown_with_resource_key_period_and_limit_1_to_32_or_market"}},true);
      if(tool.method==="get_economy"&&args.market===true){
        const history=args.market_view==="history",exact=args.trade_id!=null;
        if(Number(args.limit??1)>32||args.before_posting!=null&&!history||
           history&&(Number(args.offset??0)!==0||[args.price,args.amount,args.trade_side,args.resource_key,args.multiplier].some(v=>v!=null))||
           exact&&(args.market_view==="quotes"||Number(args.offset??0)!==0||args.multiplier!=null)||
           args.market_view==="monthly"&&(args.multiplier!=null||args.amount!=null&&!exact)||
           args.amount!=null&&!exact&&(args.resource_key==null||args.trade_side==null))
           return toolResult({status:"invalid_request",data:{reason:"market_order_or_history_fields_mismatch"}},true);
      }
      if(tool.method==="get_economy"&&args.market!==true&&(args.market_view!=null||args.trade_id!=null||args.before_posting!=null||args.amount!==undefined||args.price!==undefined||args.multiplier!==undefined||args.trade_side!==undefined))
        return toolResult({status:"invalid_request",data:{reason:"market_true_required"}},true);
      if(tool.method==="get_economy"&&args.market===true&&((args.amount!==undefined&&args.multiplier!==undefined)||(args.price!==undefined&&args.amount===undefined)))
        return toolResult({status:"invalid_request",data:{reason:"choose_instant_multiplier_or_monthly_amount_with_optional_price"}},true);
      if(tool.method==="get_diplomacy"){
        const proposed=args.resolution_view==="proposals",borrowing=args.resolution_view==="favors",focus=args.resolution_view==="focus";
        const key=args.resolution_key!==undefined,target=args.target_country_id!==undefined,ideology=args.ideology_id!==undefined;
        const exact=args.resolution_id!==undefined;
        if(args.resolutions===true?
            args.diplomatic_view!==undefined||args.spy_networks===true||args.first_contacts===true||
            (args.resolution_view!==undefined&&!borrowing&&exact)||(!proposed&&((key&&!focus)||target||ideology))||
            (proposed&&((target||ideology)&&!key||target&&ideology))||(borrowing?!exact:args.favors!==undefined):
            exact||key||ideology||args.resolution_view!==undefined||args.favors!==undefined)
          return toolResult({status:"invalid_request",data:{reason:"community_view_or_target_mismatch"}},true);
      }
      if(tool.method==="get_government"){
        const separate=args.discoveries!=null||args.empire_choices!=null||args.archive!=null||args.civic_targets===true;
        if((args.archive||args.civic_targets)&&[args.archive,args.civic_targets,args.discoveries,args.empire_choices,args.check_choices].filter(v=>v!=null).length>1)
          return toolResult({status:"invalid_request",data:{reason:"government_choice_view_fields_mismatch"}},true);
        const ordinary=["position_id","civics","edicts","agendas","relics","group_key","option_key","policy_offset","option_offset"];
        if(separate&&ordinary.some(k=>args[k]!=null)||args.discoveries!=null&&args.empire_choices!=null||
           args.system_id!=null&&(args.discoveries!=="astral_actions"||args.action_key==null)||
           args.discoveries!=null&&args.action_key!=null&&Number(args.offset??0)!==0||
           args.action_key!=null&&args.discoveries==null&&args.empire_choices!=="ideology"||
           args.tenet_key!=null&&args.empire_choices!=="tenets"||
           args.ideology_id!=null&&args.empire_choices!=="ideology"&&args.empire_choices!=="tenets"||
           args.empire_choices!=null&&args.check_choices!=null)
          return toolResult({status:"invalid_request",data:{reason:"government_choice_view_fields_mismatch"}},true);
      }
        if(tool.method==="get_government"&&((args.civic_key!==undefined||args.add_civics!==undefined||args.remove_civics!==undefined||args.authority_key!==undefined||args.authorities===true)&&args.civics!==true||args.civics===true&&
           ["position_id","edicts","edict_key","agendas","agenda_key","relics","relic_key","group_key","option_key","policy_offset","option_offset","check_choices"].some(key=>args[key]!==undefined)))
          return toolResult({status:"invalid_request",data:{reason:"civic_filters_require_separate_civics_read",hint:"Use execute_batch with two separate get_government queries for civics and edicts."}},true);
        if(tool.method==="get_government"&&((args.authorities===true&&args.civic_key!==undefined)||
           (args.add_civics!==undefined||args.remove_civics!==undefined||args.authority_key!==undefined)&&
           (args.civic_key!==undefined||args.authorities===true||args.offset!==undefined||args.limit!==undefined)))
          return toolResult({status:"invalid_request",data:{reason:"civic_draft_cannot_use_exact_key_or_paging"}},true);
       if(tool.method==="get_government"&&(args.edict_key!==undefined||args.active_only!==undefined||args.available_only!==undefined)&&args.edicts!==true)
        return toolResult({status:"invalid_request",data:{reason:"edicts_true_required"}},true);
      if(tool.method==="get_government"&&(args.agenda_key!==undefined&&args.agendas!==true||
          args.agendas===true&&(args.edicts===true||args.relics===true||
            [args.position_id,args.group_key,args.option_key,args.policy_offset,args.option_offset].some(v=>v!==undefined))))
        return toolResult({status:"invalid_request",data:{reason:"agenda_view_fields_mismatch"}},true);
      if(tool.method==="get_government"&&(args.option_key!==undefined&&args.group_key===undefined||
          args.group_key!==undefined&&(args.edicts===true||args.relics===true||args.policy_offset!==undefined)))
        return toolResult({status:"invalid_request",data:{reason:"exact_policy_fields_mismatch"}},true);
       if(tool.method==="get_species"&&(
          (args.template_action!==undefined&&(args.modification!==true||args.species_id===undefined||args.offset!==undefined||args.limit!==undefined))||
          ((args.plural!==undefined||args.adjective!==undefined)&&!args.name)||
          ((args.name!==undefined||args.trait_keys!==undefined)&&!["create","modify"].includes(String(args.template_action)))||
          ((args.source_species_id!==undefined||args.colony_ids!==undefined)&&args.template_action!=="apply")))
         return toolResult({status:"invalid_request",data:{reason:"template_draft_fields_mismatch"}},true);
       if(tool.method==="get_species"&&[args.trait_key,args.editor_only,args.available_only].some(v=>v!==undefined)&&
          (args.modification!==true||args.species_id===undefined||args.template_action!==undefined||
           args.trait_key!==undefined&&Number(args.offset??0)!==0))
         return toolResult({status:"invalid_request",data:{reason:"trait_filters_require_species_modification_detail"}},true);
       if(tool.method==="get_species"&&args.species_view!==undefined&&
          (args.rights!==undefined||args.modification!==undefined||args.species_id!==undefined&&Number(args.offset??0)!==0))
         return toolResult({status:"invalid_request",data:{reason:"species_view_excludes_rights_modification_or_detail_offset"}},true);
       if(tool.method==="get_species"&&args.modification===true&&(args.rights===true||args.default_rights!==undefined||args.right_group!==undefined||args.right_key!==undefined))
         return toolResult({status:"invalid_request",data:{reason:"species_modification_excludes_rights_selectors"}},true);
       if(tool.method==="get_species"&&args.default_rights===true&&(args.rights!==true||args.species_id!==undefined))
         return toolResult({status:"invalid_request",data:{reason:"default_rights_require_rights_without_species_id"}},true);
       if(tool.method==="get_species"&&(args.right_group!==undefined||args.right_key!==undefined)&&
          (args.rights!==true||args.species_id===undefined&&args.default_rights!==true))
         return toolResult({status:"invalid_request",data:{reason:"rights_require_species_or_default_scope"}},true);
      if(tool.method==="get_galaxy"){
        const region=args.center_system_id!=null||args.jumps!=null;
        const chart=args.map===true||args.system_id!=null||region||args.overview===true;
        if((args.sector_id!=null||args.unassigned===true)&&args.sectors!==true||
           args.sectors===true&&(chart||args.sector_id!=null&&args.unassigned===true))
          return toolResult({status:"invalid_request",data:{reason:"sector_query_fields_mismatch"}},true);
        if(args.overview===true&&(args.map===true||region||args.system_id!=null)||args.lane_offset!=null&&args.system_id==null||
           args.system_id!=null&&(region||Number(args.offset??0)>0)||args.window_id!=null&&!chart||
           chart&&Number(args.offset??0)>0&&args.window_id==null)
          return toolResult({status:"invalid_request",data:{reason:"galaxy_view_fields_mismatch",restart_offset:0}},true);
      }
      if(tool.method==="get_armies"&&args.army_settings===true&&
         (args.planet_id===undefined||args.army_id!==undefined||args.fleet_id!==undefined||args.garrison_actions===true))
        return toolResult({status:"invalid_request",data:{reason:"army_settings_require_exact_planet"}},true);
      if(tool.method==="get_armies"&&args.garrison_actions===true&&
         (args.planet_id===undefined||args.fleet_id!==undefined))
        return toolResult({status:"invalid_request",data:{reason:"garrison_actions_require_exact_planet"}},true);
      if(tool.method==="get_government"&&((args.relic_key!==undefined&&args.relics!==true)||
          args.relics===true&&(args.edicts===true||args.position_id!==undefined)))
        return toolResult({status:"invalid_request",data:{reason:"relic_view_fields_mismatch"}},true);
      if(tool.method==="get_situations"&&(args.astral_rift_id!==undefined&&args.astral_rifts!==true||
        args.astral_rifts===true&&["site_id","archaeological_sites","science_fleet_id","projects","project_id","event_chains","chain_key",
          "situation_id","key","planet_id","approach_offset"].some(k=>args[k]!==undefined)))
        return toolResult({status:"invalid_request",data:{reason:"rift_view_fields_mismatch"}},true);
      if(tool.method==="get_situations"&&args.situation_id!==undefined&&
        (Number(args.offset??0)!==0||["projects","project_id","key","planet_id","site_id","science_fleet_id",
        "event_chains","chain_key","archaeological_sites"].some(k=>args[k]!==undefined)))
        return toolResult({status:"invalid_request",data:{reason:"situation_detail_fields_mismatch"}},true);
      if(tool.method==="get_situations"&&(args.chain_key!==undefined&&args.event_chains!==true||
        args.event_chains===true&&["archaeological_sites","site_id","science_fleet_id","projects","project_id",
          "situation_id","planet_id","key","approach_offset"].some(k=>args[k]!==undefined)))
        return toolResult({status:"invalid_request",data:{reason:"event_chain_view_fields_mismatch"}},true);
      if(tool.method==="get_situations"&&((args.site_id!==undefined||args.science_fleet_id!==undefined)&&args.archaeological_sites!==true||
        args.archaeological_sites===true&&(args.projects===true||args.project_id!==undefined||args.situation_id!==undefined||args.planet_id!==undefined||args.key!==undefined)))
        return toolResult({status:"invalid_request",data:{reason:"archaeology_view_fields_mismatch"}},true);
       if(tool.method==="get_diplomacy"&&((args.first_contact_id!==undefined||args.check_choices!==undefined)&&args.first_contacts!==true||
           args.first_contacts===true&&(args.resolutions===true||args.target_country_id!==undefined)))
         return toolResult({status:"invalid_request",data:{reason:"first_contact_view_fields_mismatch"}},true);
       if(tool.method==="get_diplomacy"){
         const options=args.operation_options===true;
         const draft=args.spy_target_id!==undefined||args.operation_key!==undefined||args.asset_ids!==undefined||args.auto_accept!==undefined;
         const operation=args.spy_operation_id!==undefined;
         const opPage=args.operation_offset!==undefined,assets=args.asset_offset!==undefined;
         const details=args.operation_asset_offset!==undefined||args.operation_event_offset!==undefined;
         const network=args.network_id!==undefined;
         if(args.spy_networks===true?
           args.resolutions===true||args.resolution_id!==undefined||args.first_contacts===true||args.first_contact_id!==undefined||
           args.target_country_id!==undefined||args.check_choices!==undefined||Number(args.limit??1)>32||
           (options?(!network||opPage||operation||assets||details||Number(args.limit??1)>8||
              args.spy_target_id!==undefined&&args.operation_key===undefined):
            (draft||!network&&(assets||opPage||operation)||network&&Number(args.offset??0)!==0||
             details&&!operation||opPage&&operation||assets&&(opPage||operation))):
           options||draft||network||assets||opPage||operation||details)
           return toolResult({status:"invalid_request",data:{reason:"spy_network_view_fields_mismatch"}},true);
       }
       if(tool.method==="get_war_options"&&(args.proxy_war?
         args.war_id!==undefined||args.defender_war_goals!==undefined:args.attacker_country_id!==undefined))
         return toolResult({status:"invalid_request",data:{reason:"proxy_war_query_mismatch"}},true);
       if(tool.method==="get_war_options"&&args.defender_war_goals&&args.war_id===undefined)
         return toolResult({status:"invalid_request",data:{reason:"defender_goals_require_war_id"}},true);
       const invalidDraft=draftError(tool.method,args);
       if(invalidDraft)return toolResult({status:"invalid_request",data:{reason:invalidDraft,submitted:false}},true);
       if((tool.method==="get_diplomacy"&&(args.proposal_id!==undefined||args.terms_offset!==undefined)&&
           ((args.diplomatic_view!=="federation_votes"&&
             !(args.diplomatic_view==="war_invitations"&&args.terms_offset===undefined))||
             args.proposal_id===undefined||Number(args.offset??0)!==0))||
          (tool.method==="get_diplomatic_offers"&&args.terms_offset!==undefined&&
            (args.proposal_id===undefined||Number(args.offset??0)!==0)))
         return toolResult({status:"invalid_request",data:{reason:"terms_offset_requires_exact_proposal_without_outer_offset"}},true);
       if(tool.method==="get_diplomacy"&&(args.diplomatic_view!==undefined?
         args.spy_networks===true||args.resolutions===true||args.resolution_id!==undefined||args.first_contacts===true||
         args.first_contact_id!==undefined||(args.diplomatic_view!=="pre_ftl"&&(args.target_country_id!==undefined)!==(args.diplomatic_view==="intelligence"))||args.check_choices!==undefined||
          (args.diplomatic_view==="trade_terms"?(args.deal_id===undefined||Number(args.offset??0)>4096||Number(args.limit??1)>8):
          (args.deal_id!==undefined||Number(args.limit??1)>32)):
          args.deal_id!==undefined))
         return toolResult({status:"invalid_request",data:{reason:"diplomatic_view_fields_mismatch"}},true);
      if(tool.method==="get_planet_build_options"){
        const error=constructionSelectorError(args);
        if(error)return toolResult({status:"invalid_request",data:{reason:error,
          ...(error==="zone_slot_id_only_for_zone_construction"?{
            hint:"A zone_slot_id identifies the slot, not the zone occupying it. Read zones, then use zone_id for a building or zone_slot_id for a zone.",
            next:{method:"get_planets",params:{planet_id:args.planet_id,management:true,section:"zones",
              ...(args.zone_slot_id!==undefined?{zone_slot_id:args.zone_slot_id}:{})}}}:{})}},true);
      }
      // A section and one explicit target identify a management read. Never
      // guess the target or change binding, country, or the SP/P0 route.
      if(tool.method==="get_planets"&&args.section!==undefined&&args.management===undefined&&
         (args.planet_id!==undefined)!==(args.colony_id!==undefined))
        args={...args,management:true};
      if(tool.method==="get_planets"&&args.management===true&&args.section!=="terraforming"&&Number(args.limit)>32)
        args={...args,limit:32}; // A read limit is an upper bound. Keep the native continuation offset.
      if((tool.method==="get_planets"||tool.method==="get_colonies")&&args.management!==true&&
        (args.planet_id!==undefined||args.colony_id!==undefined)&&
        ((args.planet_id!==undefined&&args.colony_id!==undefined)||Number(args.offset??0)!==0))
        return toolResult({status:"invalid_request",data:{reason:"exact_colony_use_one_id_without_offset"}},true);
      if(tool.method==="get_planets"&&(args.section==="resettlement"?args.pop_group_id===undefined:
        args.pop_group_id!==undefined&&(args.section!=="population"||Number(args.offset??0)!==0)||args.target_colony_id!==undefined))
        return toolResult({status:"invalid_request",data:{reason:"resettlement_requires_pop_group_id_and_optional_target_colony_id"}},true);
      if(tool.method==="get_planets"&&args.stratum_offset!==undefined&&(args.section!=="jobs"||args.job_id!==undefined))
        return toolResult({status:"invalid_request",data:{reason:"stratum_page_requires_colony_jobs"}},true);
      if(tool.method==="get_planets"&&args.assignment_offset!==undefined&&args.job_id===undefined&&
        !(args.section==="population"&&args.pop_group_id!==undefined))
        return toolResult({status:"invalid_request",data:{reason:"assignment_page_requires_one_job_or_pop_group"}},true);
      if(tool.method==="get_planets"&&(args.job_id===undefined?
        args.workforce_limit_raw!==undefined||args.automated_workforce_limit_raw!==undefined:
        args.section!=="jobs"||Number(args.offset??0)!==0))
        return toolResult({status:"invalid_request",data:{reason:"job_detail_requires_jobs_section_job_id_and_no_outer_offset"}},true);
      if(tool.method==="get_planets"&&(
        args.queue_item_id!==undefined&&(args.section!=="queue"||Number(args.offset??0)!==0)||
        args.deposit_id!==undefined&&(args.section!=="features"||Number(args.offset??0)!==0)||
        args.modifier_offset!==undefined&&args.deposit_id===undefined||
        (args.link_index!==undefined||args.target_planet_class!==undefined)&&args.section!=="terraforming"||
        args.link_index!==undefined&&Number(args.offset??0)!==0||
        args.period!==undefined&&args.section!=="demographics"||
        args.species_id!==undefined&&(args.section!=="demographics"||Number(args.offset??0)!==0)||
        args.district_id!==undefined&&args.section!=="zones"&&args.section!=="districts"||
        args.zone_slot_id!==undefined&&(args.section!=="zones"||Number(args.offset??0)!==0)||
        (args.zone_id!==undefined||args.building_id!==undefined)&&args.section!=="buildings"))
        return toolResult({status:"invalid_request",data:{reason:"colony_section_selector_mismatch"}},true);
      if(tool.method==="get_planets"&&(
        args.section==="terraforming"?(args.management!==true||args.planet_id===undefined||args.colony_id!==undefined||args.decision_key!==undefined):
        args.management===true?((args.colony_id===undefined)===(args.planet_id===undefined)||
          args.decision_key!==undefined&&args.section!==undefined&&args.section!=="decisions"):
          (args.section!==undefined||args.decision_key!==undefined)))
        return toolResult({status:"invalid_request",data:{reason:"colony_management_requires_management_true_and_one_colony_id_or_planet_id"}},true);
      if(tool.method==="get_fleets"&&args.ship_ids!==undefined&&
         Object.keys(args).some(k=>args[k]!=null&&!["session_id","player_id","ship_ids","offset","limit","detail"].includes(k)))
        return toolResult({status:"invalid_request",data:{reason:"ship_locations_use_ids_and_paging_only"}},true);
      if(tool.method==="get_fleets"&&args.fleet_id!=null&&args.composition===undefined&&
          (args.ship_roster===true||args.queued_items===true))args={...args,composition:true};
      if(tool.method==="get_fleets"&&args.role==="templates"&&["fleet_id","composition","queued_items","ship_roster","design_id","target_design_id","retrofit_options","megastructure_offset","list_key"].some(k=>args[k]!=null))
        return toolResult({status:"invalid_request",data:{reason:"template_view_fields_mismatch"}},true);
      if(tool.method==="get_fleets"&&args.role!=="templates"&&(args.retrofit_options===true?
         args.composition!==undefined||args.role!==undefined||args.megastructure_offset!==undefined||
         args.ship_roster!==undefined||args.queued_items!==undefined||args.list_key!==undefined||
         (args.template_id!==undefined&&args.fleet_id!==undefined)||
         (args.design_id!==undefined&&args.fleet_id===undefined&&args.template_id===undefined)||
         (args.target_design_id!==undefined&&args.design_id===undefined):
         args.template_id!==undefined||args.design_id!==undefined||args.target_design_id!==undefined))
        return toolResult({status:"invalid_request",data:{reason:"retrofit_view_fields_mismatch"}},true);
      if(tool.method==="get_fleets"&&(args.composition===true?
        args.fleet_id==null||args.role!==undefined||args.megastructure_offset!==undefined||
          (args.ship_roster===true&&args.queued_items===true):
        args.ship_roster!==undefined||args.queued_items!==undefined))
        return toolResult({status:"invalid_request",data:{reason:"composition_requires_one_fleet_and_one_view"}},true);
      if(tool.method==="get_military_ship_build_options"&&(args.starbase_management===true?
        (args.ship_role!==undefined||args.design_id!==undefined||
         (["build_queue","shipyard_queue"].includes(String(args.category))&&
          (args.starbase_id===undefined&&args.system_id===undefined||args.slot_index!==undefined||args.construction_key!==undefined))):[args.slot_index,args.category,args.construction_key].some(x=>x!==undefined)))
        return toolResult({status:"invalid_request",data:{reason:"choose_starbase_management_or_ship_design"}},true);
      // A design page can be requested with an SP observer and redundant
      // paired flags. Only collapse an exact, same-country SP identity.
      // Never manufacture a player ID, rebind or fall back after a request.
      const observerPrefix="observer-"+args.session_id+"-"+args.country_id+"-";
      const observerDesign=!tool.changesState&&world===undefined&&tool.method==="get_ship_designs"&&
        args.p0===true&&typeof args.country_id==="number"&&args.session_id?.startsWith("sp-")&&
        args.player_id?.startsWith(observerPrefix)&&/^[0-9]+$/.test(args.player_id.slice(observerPrefix.length));
      const designCountry=args.country_id;
      if(observerDesign){
        args={...args};delete args.p0;delete args.country_id;
      }
      const invalid=designEditError(tool.method,args)??p0Invalid(tool.method,args);
      if(invalid)return toolResult({status:"invalid_request",data:{reason:invalid,submitted:false,
        ...(invalid==="upgrade_building_fields_mismatch"?
          {hint:"普通 district 或 building 省略 building_id 和 commit。仅建筑需要 zone_id。升级、替换或修理建筑须带 building_id、zone_id、operation_id 和 commit=true。联机另需 confirm=true 和 operation_id。已受理或状态未知时只查原单。"}:
          invalid==="singleplayer_full_strategy_confirmation_and_id_required"?
          {required:{commit:true,confirm:true},missing:["session_id","player_id","operation_id","confirm","commit"].filter(k=>args[k]==null),
            discover:{method:tool.method,action:args.action},hint:"SP business requires the current full_strategy hold and operation_id. Omit domain. Use enabled only where required by the action. Check confirmation flags in discovery."}:
          invalid==="domain_action_fields_mismatch"&&args.action?{discover:{method:"set_domain_control",action:args.action}}:
          invalid==="p0_cursor_requires_scope"?{hint:"单人 changes 只传 session_id、player_id、after_revision，不传 event_cursor。L0 确认游标仍用 wait_for_update。"}:
          invalid==="p0_scope_required"&&!tool.changesState&&args.player_id?.startsWith("observer-")?
          {scope:"singleplayer_observer",check_identity:true,hint:"先查 ai_player_control(op=identity) 核实本局和目标。单人只读沿用现有 session_id、player_id，省略 p0 和 country_id。若国家不一致，停止查询，不得自动重绑。"}:
          args.player_id?.startsWith("observer-")&&invalid==="p0_required"&&missionMethods.has(tool.method)?
          {hint:"Single player uses the action's commit and operation_id, without P0 fields. For required fields query get_status.discover by method.",method:tool.method}:
          args.player_id?.startsWith("observer-")&&invalid.startsWith("p0_")?
          {hint:"该 player_id 是单人绑定。单人科研与普通建设省略 p0、confirm、country_id、expected_control_version 和 expected_world_id。查 session 确认，已发送的只查原单。"}:{})}},true);
      if(accepting&&world===undefined&&explicitStop)accepting.controller.abort();
      const { session_id, player_id, list_key, list_offset, brief, ...parameters } = args as ToolArguments;
      if(tool.method==="get_star_systems"){
        const {purpose,from_system_id,max_jumps,body_start,deposit_start,resource,species_id,window_id,available_only,route_fleet_id}=parameters;
        const route=route_fleet_id!==undefined;
        const search=purpose!==undefined;
        const killerTargets=purpose==="planet_killer_targets";
        const scienceTasks=purpose==="science_tasks"||killerTargets;
        const projectMap=purpose==="projects"||purpose==="debris"||scienceTasks;
        const extra=[from_system_id,max_jumps,resource,species_id,body_start,deposit_start,available_only];
        if(killerTargets!==(parameters.fleet_id!=null)||killerTargets&&parameters.science_fleet_id!=null||
           route&&search||route&&parameters.system_id==null||!search&&extra.some(x=>x!==undefined)||
           !route&&!search&&window_id!==undefined||
           (route||search)&&(list_key!=null||list_offset!=null||parameters.detail===true||parameters.only_unsurveyed===true||
             parameters.max_distance_from_capital!=null||parameters.constructor_fleet_id!=null&&purpose!=="outpost"||
             parameters.science_fleet_id!=null&&purpose!=="unsurveyed"&&!projectMap||
             ((Number(parameters.offset)>0||body_start!=null||deposit_start!=null)&&window_id==null))||
           search&&(Number(parameters.limit)>50||(purpose==="bodies"||projectMap)&&parameters.system_id==null||
             projectMap&&[from_system_id,max_jumps,resource,species_id,body_start,deposit_start].some(x=>x!==undefined)||
             purpose==="science_tasks"&&parameters.science_fleet_id==null||
             resource!=null&&purpose!=="deposit"||species_id!=null&&purpose!=="colonizable"||
             body_start!=null&&!["bodies","colonizable","deposit"].includes(String(purpose))||
             deposit_start!=null&&(purpose!=="deposit"||body_start==null)||
             available_only!=null&&purpose!=="outpost"&&purpose!=="colonizable"&&!scienceTasks&&!(purpose==="unsurveyed"&&parameters.science_fleet_id!=null)))
          return toolResult({status:"invalid_request",data:{reason:"map_query_fields_mismatch",...(route?{hint:"Use route_fleet_id + system_id alone for the route. Use a second batch item with system_id and detail=true for the system."}:{})}},true);
      }
      if(tool.method==="get_status"){
        // An explicit attention request is the targeted status view. A redundant
        // L1 from the previous digest must not turn this into two native reads.
        if(parameters.attention===true&&parameters.level==="L1")delete parameters.level;
        const {attention,attention_id,window_id,offset,limit,outliner,level,diagnostics,after_revision}=parameters;
        if((attention||outliner||level||diagnostics)&&(!session_id||!player_id))
          return toolResult({status:"not_bound",data:{reason:"empire_status_requires_session_and_player"}},true);
        if(attention?outliner||level||diagnostics!==undefined||after_revision!==undefined||
           (attention_id!==undefined&&(offset!==undefined||limit!==undefined))||(Number(offset)>0&&!window_id):
           parameters.kind!==undefined||[attention_id,window_id,offset,limit].some(x=>x!==undefined))
          return toolResult({status:"invalid_request",data:{reason:"attention_query_fields_mismatch"}},true);
      }
      if((tool.method==="get_diplomatic_actions"||tool.method==="propose_diplomatic_action")&&parameters.trade){
        const trade={...parameters.trade as Record<string,unknown>};
        for(const side of ["give","receive"]){
          if(!trade[side])continue;
          const terms={...trade[side] as Record<string,unknown>};
          if(terms.sensor_link===false)delete terms.sensor_link;
          if(terms.action_value_raw==="0")delete terms.action_value_raw;
          for(const kind of ["resources","monthly_resources"])
            if(terms[kind]&&Object.keys(terms[kind] as object).length===0)delete terms[kind];
          if(Object.keys(terms).length)trade[side]=terms;
          else delete trade[side];
        }
        parameters.trade=trade;
      }
      if(tool.method==="order_fleet_move"){
        const action=parameters.action;
        if((parameters.target_x_raw!=null||parameters.target_y_raw!=null)&&
           (action!=null||parameters.target_x_raw==null||parameters.target_y_raw==null||parameters.target_system_id==null))
          return toolResult({status:"invalid_request",data:{reason:"local_coordinates_require_both_axes_and_system_move",submitted:false}},true);
        const orbit=action==="orbit_planet",use=action==="use_bypass",explore=action==="explore_bypass";
        const native=orbit||use||explore;
        if(action==="cancel"){
          if(parameters.commit!==true||parameters.native_order_id===undefined||parameters.fleet_id===undefined||
             parameters.append_queue||parameters.replace_current||
             [parameters.planet_id,parameters.ship_id,parameters.target_system_id,parameters.bypass_id,parameters.destination_bypass_id]
               .some(v=>v!==undefined))
            return toolResult({status:"invalid_request",data:{reason:"move_cancellation_fields_mismatch",submitted:false}},true);
          delete parameters.append_queue;delete parameters.replace_current;
        }else if(parameters.native_order_id!==undefined){
          return toolResult({status:"invalid_request",data:{reason:"native_order_id_requires_cancel",submitted:false}},true);
        }else if(native){
          if(parameters.commit!==true||parameters.fleet_id===undefined||parameters.replace_current===true&&parameters.append_queue===true||parameters.ship_id!==undefined||
            (parameters.planet_id!==undefined)!==orbit||(parameters.bypass_id!==undefined)!==(use||explore)||
            (parameters.target_system_id!==undefined)!==use||(!use&&parameters.destination_bypass_id!==undefined))
            return toolResult({status:"invalid_request",data:{reason:"native_navigation_fields_mismatch",submitted:false}},true);
          if(parameters.replace_current!==true)delete parameters.replace_current;
          if(parameters.p0!==true)delete parameters.confirm;
        }else if(parameters.action!==undefined||parameters.target_system_id===undefined||
          [parameters.planet_id,parameters.bypass_id,parameters.destination_bypass_id,parameters.commit].some(v=>v!==undefined))
          return toolResult({status:"invalid_request",data:{reason:"fleet_move_fields_mismatch",submitted:false}},true);
      }
      // Replacement and explicit cancellation have separate validated shapes.
      if(parameters.p0!==true&&(tool.method==="set_research"||tool.method==="queue_construction"))delete parameters.confirm;
      if(tool.method==="set_empire_control_mode"&&parameters.mode==="native"&&
          Object.keys(parameters).some(k=>k!=="mode"&&k!=="operation_id"))
        return toolResult({status:"invalid_request",data:{submitted:false,reason:"native_release_fields",
          hint:"单人交还只传 session_id、player_id、mode=native 和唯一 operation_id。"}},true);
      if(tool.method==="list_empires"&&parameters.prepare_country_id!==undefined&&(!session_id||player_id!==undefined))
        return toolResult({status:"invalid_request",data:{reason:"prepare_requires_session_without_player",submitted:false}},true);
      if(!tool.changesState&&session_id&&player_id==="p0-"+session_id&&p0Reads.has(tool.method))
        parameters.p0=true;
      const operationId=tool.changesState?String(parameters.operation_id??parameters.build_token??randomUUID()):undefined;
      if(tool.method==="propose_diplomatic_action"&&parameters.action==="action_sow_peace"&&parameters.stacks===1)delete parameters.stacks;
      if(tool.changesState)delete parameters.operation_id;
      const nextReceipt=(id:unknown)=>typeof id==="string"&&session_id&&player_id&&
        (parameters.p0!==true||parameters.country_id!==undefined)?{
          tool:settings.toolMode==="full"?"ai_player_get_control_state":"ai_player_control",
          arguments:{...(settings.toolMode==="full"?{}:{op:"state"}),session_id,player_id,operation_id:id,
            ...(parameters.p0===true?{p0:true,country_id:parameters.country_id}:{})}
        }:undefined;
      if((tool.method==="get_military_action"||tool.method==="order_military_action")&&
         (parameters.action==="set_home_base"||parameters.starbase_id!==undefined&&parameters.action!=="upgrade")){
        const {p0,country_id,confirm,expected_world_id,expected_control_version,...selection}=parameters;
        if(!homeBaseFieldsValid(selection))
          return toolResult({status:"invalid_request",data:{reason:"home_base_fields_mismatch",submitted:false}},true);
      }else if((tool.method==="get_military_action"||tool.method==="order_military_action")&&(parameters.action==="clear_orders"||parameters.action==="go_mia")){
        const {p0,country_id,confirm,expected_world_id,expected_control_version,...selection}=parameters;
        if(!fleetGroupFieldsValid(selection))
          return toolResult({status:"invalid_request",data:{reason:"fleet_group_fields_mismatch",submitted:false}},true);
      }else if((tool.method==="get_military_action"||tool.method==="order_military_action")&&(parameters.action==="direct_attack"||parameters.action==="follow_fleet")){
        const {p0,country_id,confirm,expected_world_id,expected_control_version,...selection}=parameters;
        if(!directAttackFieldsValid(selection))
          return toolResult({status:"invalid_request",data:{reason:"direct_attack_fields_mismatch",submitted:false}},true);
      }else if((tool.method==="get_military_action"||tool.method==="order_military_action")&&parameters.action==="upgrade"){
        const {p0,country_id,confirm,expected_world_id,expected_control_version,...selection}=parameters;
        if(!upgradeFieldsValid(selection,tool.method==="get_military_action"))
          return toolResult({status:"invalid_request",data:{reason:"upgrade_requires_shipyard_queue_or_site_search",submitted:false}},true);
      }else if((tool.method==="get_military_action"||tool.method==="order_military_action")&&parameters.action==="merge"&&parameters.p0!==true){
        if(!mergeFieldsValid(parameters))
          return toolResult({status:"invalid_request",data:{reason:"merge_fleet_fields_mismatch",submitted:false}},true);
      }else if((tool.method==="get_military_action"||tool.method==="order_military_action")&&parameters.p0!==true){
        const field=({direct_attack:"target_fleet_id",follow_fleet:"target_fleet_id",merge:"other_fleet_id",split_ship:"ship_id",template_add_one:"design_id",template_remove_one:"design_id",stance:"stance",upgrade:"construction_queue_id"} as Record<string,string>)[String(parameters.action)];
        const extras=field==="design_id"?Number(parameters.amount!==undefined)+Number(parameters.expected_desired!==undefined)+Number(parameters.stage_index!==undefined)+Number(parameters.expected_template_id!==undefined):0;
        if((field && parameters[field]===undefined)||Object.keys(parameters).length!==(field?3:2)+extras)
          return toolResult({status:"invalid_request",data:{reason:"military_action_fields_mismatch"}},true);
      }
      if(tool.method==="get_army_recruit_options"&&parameters.residents_only===true&&
          (parameters.species_id!==undefined||parameters.build_token!==undefined))
        return toolResult({status:"invalid_request",data:{reason:"resident_page_excludes_species_and_build_token"}},true);
      if(tool.method==="order_survey"){
        if(parameters.project_id!==undefined&&parameters.action!=="collect_data")
          return toolResult({status:"invalid_request",data:{reason:"project_id_requires_collect_data",submitted:false}},true);
        if(parameters.site_id!==undefined&&parameters.action!=="excavate_site")
          return toolResult({status:"invalid_request",data:{reason:"site_id_requires_excavation",submitted:false}},true);
        if(parameters.action==="excavate_site"){
          if(parameters.commit!==true||playerActions.excavate_site.required.some(k=>parameters[k]===undefined)||
            parameters.replace_current===true||["leader_id","ship_id","planet_id","target_system_id"].some(k=>parameters[k]!==undefined))
            return toolResult({status:"invalid_request",data:{reason:"excavation_requires_fleet_site_and_commit",submitted:false}},true);
          delete parameters.replace_current;
        }else if(parameters.action==="collect_data"){
          if(parameters.commit!==true||parameters.fleet_id===undefined||parameters.replace_current===true&&parameters.append_queue===true||
            playerActions.collect_data.anyOf.filter(k=>parameters[k]!==undefined).length!==1||
            ["leader_id","ship_id","planet_id"].some(k=>parameters[k]!==undefined))
            return toolResult({status:"invalid_request",data:{reason:"collect_data_requires_fleet_and_one_target",submitted:false}},true);
          if(parameters.replace_current!==true)delete parameters.replace_current;
        }else if(parameters.action==="research_anomaly"||parameters.action==="auto_survey"){
          if(parameters.commit!==true||parameters.fleet_id===undefined||
             Number(parameters.planet_id!==undefined)+Number(parameters.target_system_id!==undefined)!==Number(parameters.action==="research_anomaly")||
             (parameters.append_queue&&parameters.replace_current)||
             ["leader_id","ship_id"].some(k=>parameters[k]!==undefined))
            return toolResult({status:"invalid_request",data:{reason:"survey_action_fields_mismatch",submitted:false}},true);
        }else if(parameters.action==="assign_scientist"){
          if(parameters.leader_id===undefined || parameters.commit!==true || parameters.ship_id!==undefined || parameters.planet_id!==undefined ||
              parameters.target_system_id!==undefined || parameters.append_queue || parameters.replace_current)
            return toolResult({status:"invalid_request",data:{reason:"assignment_fields_mismatch"}},true);
          delete parameters.append_queue;delete parameters.replace_current;
        }else if((parameters.target_system_id===undefined&&parameters.planet_id===undefined) || parameters.leader_id!==undefined || parameters.commit!==undefined)
          return toolResult({status:"invalid_request",data:{reason:"survey_fields_mismatch"}},true);
        else {
          parameters.append_queue??=false;
          parameters.replace_current??=false;
        }
      }
      if(tool.method==="get_ship_designs"&&(parameters.layout_view!==undefined?
         parameters.design_id==null||parameters.layout_view==="stages"&&parameters.stage_index!=null||
         (parameters.layout_view==="slots")!==(parameters.section_index!=null)||
         list_key!=null||list_offset!=null||["reference_offset","reference_limit","detail","hull_key"].some(k=>parameters[k]!=null):
         parameters.stage_index!=null||parameters.section_index!=null||parameters.expected_version!=null))
        return toolResult({status:"invalid_request",data:{reason:"layout_view_requires_exact_design_and_matching_indices"}},true);
      if (list_key!==undefined || list_offset!==undefined) {
        if (tool.method==="get_ship_designs" && parameters.design_id===undefined)
          return toolResult({status:"invalid_request",data:{reason:"detail_list_requires_design_id"}},true);
        if (!list_key || (parameters.fleet_id===undefined && parameters.system_id===undefined && parameters.design_id===undefined && !parameters.section_key && !parameters.component_key && !parameters.hull_key &&
          !["planet_id","colony_id","species_id","position_id","leader_id","target_country_id","situation_id","project_id","relic_key","first_contact_id","site_id","group_key","megastructure_id","key","resource_key","tech_key","action_key","ideology_id","tenet_key","deal_id"].some(k=>parameters[k]!==undefined)))
          return toolResult({status:"invalid_request",data:{reason:"detail_list_requires_exact_id"}},true);
        if (["get_star_systems","get_fleets","get_ship_designs","get_ship_design_options"].includes(tool.method)) parameters.detail=true;
      }
      try {
        if(tool.method==="list_empires"&&typeof parameters.empire_name==="string"){
          if(!session_id||player_id!==undefined||Object.keys(parameters).some(k=>k!=="empire_name"&&k!=="limit"))
            return toolResult({status:"invalid_request",data:{reason:"name_lookup_requires_session_and_empire_name_only"}},true);
          return toolResult(await namedEmpire(client,session_id,parameters.empire_name,signal));
        }
        if(tool.method==="validate_ship_design" && parameters.revision_mode!==undefined && parameters.expected_version===undefined)
          return toolResult({status:"invalid_request",data:{reason:"revision_requires_expected_version",submitted:false,
            hint:"替换或修改必须提供当前设计版本。若只另存为新编号，先核实 save_as_candidate 或当前所有权，再以 base_design_id 和新 name 校验，不传 revision_mode 和 expected_version。"}},true);
        if(tool.method==="set_research" && parameters.cancel_confirm && parameters.replace_current!==true)
          return toolResult({status:"invalid_request",data:{reason:"explicit_replace_current_required"}},true);
        if(tool.method==="order_army_action"&&parameters.p0!==true){
          const fields:Record<string,string[]>={move:["army_id","fleet_id","target_system_id"],
            embark:["army_id","planet_id","commit"],embark_all:["planet_id","commit"],disband:["army_id","planet_id","commit"],
            land:["army_id","fleet_id","planet_id","commit"],invade:["army_id","fleet_id","planet_id","commit"],
            retreat:["army_id","planet_id","ground_combat_id","commit"]};
          const keys=fields[String(parameters.action)];
          const landing=parameters.action==="land"||parameters.action==="invade";
          const queueFields=landing?Number(parameters.append_queue!==undefined)+Number(parameters.replace_current!==undefined):0;
          if(!keys || keys.some(k=>parameters[k]===undefined) || Object.keys(parameters).length!==keys.length+1+queueFields)
            return toolResult({status:"invalid_request",data:{reason:"army_action_fields_mismatch"}},true);
        }
        if (tool.method === "propose_diplomatic_action" &&
            envoyActions.some(action => action === parameters.action) !== (parameters.envoy_id !== undefined)) {
          return toolResult({ status: "invalid_request", data: { reason: "invalid_envoy_selection",
            message: "Provide envoy_id exactly for action_improve_relation or action_harm_relation." } }, true);
        }
        if (parameters.append_queue && parameters.replace_current) {
          return toolResult({ status: "invalid_request", data: { reason: "mutually_exclusive_queue_modes",
            message: "append_queue and replace_current cannot both be true." } }, true);
        }
        if (tool.method === "queue_construction" && parameters.construction_type !== "zone" &&
            parameters.construction_type !== "replace_district" &&
            parameters.construction_type !== "clear_deposit_blocker" &&
            (parameters.construction_type !== "district") !== (parameters.zone_id !== undefined)) {
          const message = parameters.construction_type !== "district"
            ? "A building requires the zone_id from its get_planet_build_options row."
            : "Omit zone_id for a district and pass the district key.";
          return toolResult({ status: "invalid_request", data: { message } }, true);
        }
        if (tool.method === "get_session"){
          const live=await lite.session(signal,bridge);
          if(session_id!==undefined&&live.status==="ok"&&live.session_id!==session_id)
            return toolResult({status:"session_changed",data:{reason:"refresh_get_session_without_session_id"}},true);
          if(live.status==="ok"&&live.session_id&&live.data.paired_experiment===true&&live.data.p0){
            const next=p0.sessionNext(live.session_id,live.data.p0 as Record<string,unknown>);
            if(next)live.data.goal_next=next;
          }else soloNext(live);
          return toolResult(brief===true?briefRead("get_session",live):live);
        }
        const request={sessionId:session_id,playerId:player_id,parameters,operationId,changesState:tool.changesState,signal};
        if(parameters.p0_accept===true){
          const controller=new AbortController();
          accepting={controller,session:session_id,player:player_id,country:parameters.country_id};
          const external=AbortSignal.any([signal,controller.signal]);
          request.signal=AbortSignal.any([external,AbortSignal.timeout(12000)]);
          try{
            const report=await p0.acceptance(request,external,async(method,input,cancel,fence)=>{
              const target=nativeTools.find(t=>t.method===method);
              const parsed=target&&schema(target).safeParse(input);
              if(!target||!parsed?.success)return {status:"invalid_request",data:{reason:"p0_recipe_input_invalid"}};
              return (await invoke(target,parsed.data,cancel,fence,parameters.replace_current===true&&parameters.cancel_confirm===true,parameters.require_busy===true)).structuredContent??{status:"response_invalid",data:{}};
            });
            return toolResult(report,!["ok","pending"].includes(report.status));
          }finally{accepting=undefined;}
        }
        if(tool.method==="get_control_state"){
          const pages=[parameters.army_receipt_offset,parameters.diplomatic_receipt_offset,parameters.detail_receipt_offset]
            .filter(v=>v!==undefined).length;
          if((pages>0&&(pages!==1||parameters.operation_id===undefined||parameters.inspect_method!==undefined))||
             (parameters.detail_version!==undefined&&parameters.detail_receipt_offset===undefined))
            return toolResult({status:"invalid_request",data:{reason:"one_original_receipt_view_required"}},true);
        }
        let reply=parameters.p0===true?await p0.request(tool.method,request,world,approvedReplacement,requireBusy,context?.receiptOnly):await readL2(client,tool.method,request);
        if(parameters.p0===true&&tool.changesState&&["set_domain_control","set_construction_mode","set_research_mode","release_construction_control","release_research_control"].includes(tool.method)&&parameters.action===undefined)lite.resetReadScope();
        if(observerDesign&&reply.status==="ok"){
          if(reply.session_id!==session_id||reply.player_id!==player_id||reply.country_id!==designCountry)
            return toolResult({status:"invalid_request",data:{reason:"observer_design_scope_changed",submitted:false,
              hint:"Stop and verify the current session, player and country using control identity."}},true);
        }
        if(tool.method==="list_empires"&&parameters.prepare_country_id!==undefined&&reply.status==="ok"&&reply.data.auto_pair){
          const target=parameters.prepare_country_id;
          const deadline=performance.now()+3500;
          let ready=false,reason:unknown="pairing_pending",probes=0;
          do{
            try{
              const probe=await bridge.request("get_session",{changesState:false,signal,deadline,parameters:{}});
              probes++;
              if(probe.session_id!==session_id||probe.data.build_id!==buildId||!multiplayer(probe)){
                reason="session_changed";break;
              }
              const state=probe.data.p0 as Record<string,unknown>|undefined;
              if(state&&state.role==="host"&&state.c===target&&state.country_id===target&&
                  state.world_verified===true&&state.owner_verified===true&&state.members_verified===true&&
                  state.ai_verified===true&&state.connection_verified===true){
                ready=true;reason="verified";break;
              }
              reason=state?.reason??"pairing_pending";
            }catch(error){
              reason=error instanceof PipeError?error.status:"pairing_probe_unavailable";break;
            }
            if(performance.now()+250>=deadline||signal.aborted)break;
            await new Promise<void>(resolve=>setTimeout(resolve,225));
          }while(!signal.aborted);
          Object.assign(reply.data,{pairing_check:{target,ready,reason,probes,control_granted:false,
            hint:"仅准备连接。后续查 session 核对真实角色、成员、C 与动作资格。未经当局授权不得接管。"}});
        }
        if(tool.method==="set_empire_control_mode"&&reply.status==="unavailable_action"&&
           reply.data.reason==="strategy_controller_or_hooks_unavailable"&&reply.data.submitted===false){
          reply.data.check_readiness={tool:settings.toolMode==="full"?"ai_player_get_control_state":"ai_player_control",
            arguments:{...(settings.toolMode==="full"?{}:{op:"state"}),session_id,player_id,inspect_method:"set_empire_control_mode"}};
          reply.data.hint="Check readiness on the same binding after a state change. The probe is read-only. Do not replace a full hold with a hybrid hold.";
        }
        if(reply.status==="ok"&&(rosterAssignments||availableHires))
          reply={...reply,data:leaderPage(reply.data,rosterAssignments,availableHires)};
        if (!tool.changesState) {
          const filters=rosterAssignments||availableHires?{...parameters,...(rosterAssignments?{assignments:true}:{}),
            ...(availableHires?{available_only:true}:{})}:parameters;
          reply=pageReply(tool.method,reply,list_key?{...filters,list_key,list_offset}:filters,inspectRead);
        }
        if(tool.method==="validate_ship_design"&&reply.status==="ok"&&reply.data.valid===true&&
           reply.data.submitted===false&&parameters.expected_version===undefined)
          reply.data.save_as_new={method:"create_ship_design",compact:{tool:"ai_player_save_design",op:"create"},
            reuse_validated_draft:true,omit:["expected_version","revision_mode"],
            ...(parameters.hull_key!==undefined?{hull_key:parameters.hull_key,base_design_id:null}:{original_retained:true}),
            requires:parameters.p0===true?["operation_id","commit","confirm"]:["operation_id","commit"]};
        if(tool.method==="order_fleet_move"&&reply.status==="invalid_target"&&reply.data.reason==="unknown_system")
          reply.data.destination_lookup={method:"get_star_systems",compact:{tool:"ai_player_space",op:"systems"},
            target_field:"system_id",route:{route_fleet_id:parameters.fleet_id,requires:["system_id"]},
            hint:"Use a known system_id as target_system_id. fleet_id identifies the moving fleet."};
        if(observerDesign&&reply.status==="ok")reply.data.scope_resolution="verified_singleplayer_design_read";
        if (["build_colony_ship","build_military_ship"].includes(tool.method) && reply.status==="invalid_target" && reply.data.design_ref_unverified===true)
          Object.assign(reply.data,{design_ref_unverified:true,old_design_id:parameters.design_id,
            requery:tool.method==="build_colony_ship"?"get_colony_ship_build_options":"get_military_ship_build_options",
            requery_parameters:{starbase_id:parameters.starbase_id,species_id:parameters.species_id,ship_role:parameters.ship_role},
            requires_explicit_selection:true,automatic_rebind:false});
        if (tool.method === "observe_empire"){
          lite.observed(reply);
          if(reply.status==="ok"&&reply.data.build_id===buildId&&reply.data.writes_allowed===true&&
             Number.isSafeInteger(reply.data.event_cursor)){
            reply.data.l0_pair=bridge.continuity?.soloPair(reply.session_id,reply.player_id)??
              {since_revision:reply.revision,event_cursor:reply.data.event_cursor};
            reply.data.next_wait=bridge.continuity?.soloStart(reply.session_id,reply.player_id);
          }
        }
        if (tool.method === "get_status" && parameters.p0!==true && parameters.diagnostics && reply.status==="ok")
          reply.data.l0_delivery=lite.diagnostics(reply);
        // A restarted client must inspect the original release and current
        // native holds together, without resending the write.
        const originalStop=tool.method==="get_control_state"&&parameters.p0!==true&&session_id&&player_id?
          bridge.continuity?.handback(session_id,player_id):undefined;
        const checkingStop=originalStop?.sent&&parameters.operation_id===originalStop.id&&
          Array.isArray(reply.data.operations)&&reply.data.operations.some(row=>row?.operation_id===originalStop.id&&
            row.method==="set_empire_control_mode"&&row.mode==="native"&&row.operation_phase==="completed"&&row.readback_confirmed===true);
        if (((tool.method === "set_empire_control_mode" && parameters.mode==="native")||checkingStop) && reply.status==="ok") {
          if(checkingStop)reply.data.operation_id=originalStop.id;
          lite.stopListening();
          await confirmRelease(client,reply,signal,!!bridge.continuity?.handback(session_id,player_id));
          const release=reply.data.release_readback as Record<string,unknown>;
          if(release.confirmed===true&&session_id&&player_id&&typeof reply.data.operation_id==="string"&&
             bridge.continuity?.handback(session_id,player_id)&&
             !bridge.continuity.markHandback(session_id,player_id,reply.data.operation_id,true))
            reply.data.stop_checkpoint_error=true;
        }
        if (tool.method==="set_empire_control_mode"||tool.method==="get_control_state")soloNext(reply);
        if (tool.method === "get_capabilities") {
          const bridge_build_id=reply.data.build_id??null;
          Object.assign(reply.data,catalog,{bridge_build_id,bridge_build_matches:bridge_build_id===buildId,
            bridge_milestone_matches:reply.data.milestone==="M5.6"});
          reply.data.runtime_lite = { default_wait_ms:45000, max_wait_ms:50000, read_only_resync:true, requires_driver:false };
          reply.data.mcp_batch_queries = { methods: batchMethods, maximum: 8, atomic: false,
            view:"decision",queries:"bound reads with method, op, params, tag and optional content",track:true,
            since_view:"reuse tracked filters for changes",refresh_view:"reuse tracked filters for current facts",
            read_index:"one tracked item",batch_cursor:"copy next_batch",from_index:"continue at next_index with the same queries" };
        }
        if(brief===true&&!world&&!list_key&&!parameters.detail){
          if(tool.method==="get_capabilities"){
            const keys=["bridge_build_id","bridge_build_matches","build_id","tool_mode","mcp_tool_count","mp_supported","control_scope","runtime_lite","mcp_batch_queries"];
            reply={...reply,data:{brief:true,...Object.fromEntries(keys.filter(k=>Object.hasOwn(reply.data,k)).map(k=>[k,reply.data[k]])),discover:{method:"get_status",params:{discover:{}}}}};
          }else reply=briefRead(tool.method,reply);
        }
        if(tool.changesState||tool.method==="get_control_state"&&parameters.operation_id!==undefined){
          const id=reply.data.operation_id??parameters.operation_id;
          const follow=nextReceipt(id);
          const op=reply.data.operation??(Array.isArray(reply.data.operations)&&reply.data.operations.length===1?reply.data.operations[0]:undefined);
          if(follow&&tool.method==="get_control_state"&&op&&op.operation_id===id){
            for(const key of ["army_receipt","diplomatic_receipt","detail_receipt"]){
              const page=op?.[key],next=page?.next_offset;
              if(Number.isSafeInteger(next)&&next>Number(page.offset??parameters[key+"_offset"]??0))
                Object.assign(follow.arguments,{[key+"_offset"]:next},
                  key==="detail_receipt"?{detail_version:page.version}:{});
            }
          }
          // A successful unbind invalidates the player_id used to query the order.
          if(follow&&!(tool.method==="clear_observation"&&reply.status==="ok"))
            reply.data.next_receipt=follow;
        }
        // Batch and decision projections need the same exact continuation as a single receipt.
        if(inspectRead&&!tool.changesState)return {content:[],structuredContent:{...reply,result_scope:resultScope(reply)}};
        const accepted = ["ok", "accepted", "effect_observed", "response_confirmed", "completed", "submitted", "queued", "preference_queued", "replacement_queued", "waiting_for_selection", "already_researching", "partial_success"];
        const constructionAccepted = tool.method === "queue_construction" &&
          ["construction_pending", "waiting_for_native_decision", "claimed_by_track", "submitted", "queued", "completed"].includes(reply.status);
        return toolResult(reply, tool.changesState && !accepted.includes(reply.status) && !constructionAccepted &&
          !(parameters.p0===true&&reply.status==="pending"));
      } catch (error) {
        if(tool.method==="get_capabilities" && error instanceof PipeError)
          return toolResult({status:error.status,data:{...catalog,bridge_connected:false,bridge_build_id:null,
            bridge_build_matches:false,message:error.message}});
        if(parameters.p0_accept&&error instanceof PipeError&&error.status==="unavailable_action")
          return toolResult({status:error.status,data:{reason:error.message,submitted:false,operation_id:operationId}},true);
        if(operationId && error instanceof PipeError && ["outcome_unknown","cancelled","request_timeout","pipe_connection_lost"].includes(error.status))
          return toolResult({status:error.status,data:{operation_id:operationId,operation_phase:"outcome_unknown",do_not_retry:true,
            readback_required:true,next_receipt:nextReceipt(operationId)}},true);
        return failedTool(error, settings);
      }
  }
  for (const { name, tool } of registrations) {
    server.registerTool(name, {
      description: tool.description,
      inputSchema: schema(tool),
      annotations: { readOnlyHint: !tool.changesState, destructiveHint: tool.method==="recruit_army" || tool.method==="embark_army" || tool.method==="resolve_event" || tool.method==="update_ship_design" || tool.method==="create_ship_design" || tool.method === "set_research" ||
        tool.method === "order_army_action" || tool.method === "order_fleet_move" || tool.method === "order_survey" || tool.method === "order_build_outpost" ||
        tool.method === "order_military_action" || tool.method === "order_build_special_expansion" || tool.method === "order_colonization" ||
        tool.method === "claim" || tool.method === "propose_diplomatic_action" || tool.method === "respond_diplomatic_offer" ||
        tool.method === "declare_war" || tool.method === "offer_peace" || tool.method==="set_construction_mode" ||
        tool.method === "set_empire_control_mode" || tool.method === "set_domain_control", openWorldHint: false }
    }, (args,ctx)=>invoke(tool,args,ctx.signal,undefined,undefined,false,ctx as PlayerReadContext));
  }

  server.registerTool("ai_player_execute_batch", {
    description: "Run up to eight read-only queries for one observation. SP brief may be set for the batch or each query. get_research accepts area, get_planet_build_options needs planet_id, get_wars accepts war_id. Only get_control_state takes an operation_id. Each answer has its own revision.",
    inputSchema: batchInput,
    annotations: { readOnlyHint: true, destructiveHint: false, openWorldHint: false }
  }, async (args, { signal }) => {
    try {
      if(accepting)return busy();
      const scoped=args.player_id==="p0-"+args.session_id;
      if((args.p0||args.country_id!==undefined)&&!scoped)
        return toolResult({status:"invalid_request",data:{reason:"p0_scope_required"}},true);
      if(scoped){
        let world:string|undefined,country=args.country_id;
        const access:Requests={request:async(method,q)=>{
          if(!p0Reads.has(method)&&!["get_control_state","get_research_control_state","get_construction_control_state","get_identity"].includes(method))
            throw new PipeError("invalid_request","P0 batch requires paired reads or control state.");
          const result=await p0.request(method,{...q,changesState:false,parameters:{...q.parameters,p0:true,country_id:country}},world);
          const state=result.data.p0 as Record<string,unknown>|undefined;
          if(typeof state?.world_id==="string")world=state.world_id;
          if(result.country_id!=null)country=result.country_id;
          return result;
        }};
        return await executeBatch(access,args,signal);
      }
      return await executeBatch(client, args, signal);
    } catch (error) {
      return failedTool(error, settings);
    }
  });

  server.registerTool("ai_player_get_events", {
    description: "P0 reads a current page for C only. Use wait_for_update for P0 control changes. Single player can read a live page of scoped open-player event metadata, situations, special projects and anomalies. The first call also supplies an open-event journal snapshot. Use event_cursor for open-event changes, or pass next_page_cursor as page_cursor for more live rows. The journal samples existing open-player records; coverage excludes event decisions and diplomatic proposals.",
    inputSchema: eventsInput,
    annotations: { readOnlyHint: true, openWorldHint: false }
  }, async (args, { signal }) => {
    if(accepting)return busy();
    const previous = args.event_cursor ?? args.page_cursor;
    if (args.event_cursor && (args.page_cursor || args.limit !== undefined)) {
      return toolResult({ status: "invalid_request", data: { message: "event_cursor selects changes. Pagination uses page_cursor and limit." } }, true);
    }
    if (previous && (previous.session_id !== args.session_id || previous.player_id !== args.player_id)) {
      return toolResult({ status: "invalid_cursor", data: { message: "The cursor belongs to another observation." } }, true);
    }
    try {
      const scope = { sessionId: args.session_id, playerId: args.player_id, signal };
      const paired=args.player_id==="p0-"+args.session_id;
      if((args.p0||args.country_id!==undefined)&&!paired)
        return toolResult({status:"invalid_request",data:{reason:"p0_scope_required"}},true);
      if(paired&&args.event_cursor)
        return toolResult({status:"invalid_cursor",data:{reason:"singleplayer_cursor",hint:"Use P0 wait_for_update with the matching L0 revision and cursor."}},true);
      if(args.page_cursor&&((args.country_id!==undefined&&args.page_cursor.country_id!==undefined&&
          args.page_cursor.country_id!==args.country_id)||
          (args.limit!==undefined&&args.page_cursor.limit!==undefined&&args.page_cursor.limit!==args.limit)))
        return toolResult({status:"invalid_cursor",data:{reason:"event_page_query_changed"}},true);
      let baseline: Record<string, unknown> | undefined;
      let sampled:Response|undefined;
      if (!paired&&!args.page_cursor) {
        const changeReply = await client.request("get_changes", {
          ...scope, parameters: { after_revision: args.event_cursor?.revision ?? 0 }
        });
        if (changeReply.status !== "ok") return toolResult(changeReply);
        if (changeReply.session_id !== args.session_id || changeReply.player_id !== args.player_id) {
          throw new PipeError("invalid_pipe_response", "The event journal returned a different scope.");
        }
        baseline = eventChanges(changeReply, args.event_cursor?.revision);
        if (args.event_cursor) return toolResult({ ...changeReply, data: {
          build_id:changeReply.data.build_id,session_generation:changeReply.data.session_generation,...baseline
        }});
        sampled=changeReply;
      }
      const page={offset:args.page_cursor?.offset??0,limit:args.page_cursor?.limit??args.limit};
      const reply = paired?await p0.pairedRead("get_events",{...scope,changesState:false,
        parameters:{...page,p0:true,country_id:args.country_id}}):await client.request("get_events",{...scope,parameters:page});
      if (reply.status !== "ok") return toolResult(reply);
      if (reply.session_id !== args.session_id || reply.player_id !== (paired?"paired-read-"+args.session_id:args.player_id)) {
        throw new PipeError("invalid_pipe_response", "The events page returned a different scope.");
      }
      // The open-event journal and the visible page are separate reads.
      // A different revision is useful evidence, never one atomic sample.
      if(sampled&&(sampled.country_id!==reply.country_id||sampled.data.build_id!==reply.data.build_id||
          sampled.data.session_generation!==reply.data.session_generation||sampled.revision>reply.revision))
        return toolResult({status:"session_changed",data:{reason:"event_baseline_scope_changed"}},true);
      if(args.page_cursor&&(args.page_cursor.revision!==reply.revision||
         args.page_cursor.country_id!==undefined&&args.page_cursor.country_id!==reply.country_id))
        return toolResult({status:"invalid_cursor",data:{reason:"event_page_snapshot_changed",revision:reply.revision}},true);
      const offset = reply.data.next_offset;
      let next = null;
      if (offset !== null) {
        const parsed = pageCursor.safeParse({
          session_id: reply.session_id, player_id: args.player_id, revision: reply.revision, offset,
          country_id:reply.country_id??undefined,limit:page.limit
        });
        if (!parsed.success) throw new PipeError("invalid_pipe_response", "The events page has an invalid next position.");
        next = parsed.data;
      }
      return toolResult({ ...reply, data: {
        ...reply.data, ...baseline, ...(sampled&&sampled.revision!==reply.revision?
          {event_baseline_revision:sampled.revision,scan_revision_changed:true}:{}), next_page_cursor: next,...(paired?{journal_available:false,scope:"paired_snapshot"}:{}),
        state_changed_since_cursor: args.page_cursor !== undefined && args.page_cursor.revision !== reply.revision
      } });
    } catch (error) {
      return failedTool(error, settings);
    }
  });

  server.registerTool("ai_player_wait_for_update", {
    description: "L0 只读等变化、待办与原单，默认 45 秒，不改暂停或速度。授权或 session 回执取 next_wait，读完原样传回确认并续等，原输入重读未确认页。裸 wait_token 不带条件。until_game_date (YYYY.MM.DD) 看 deadline.met/cause。watch 选领域、事件名、对象、数值阈值或字段变化，任一命中即提醒，紧迫事件仍返回。看 watch.matches/unavailable。attention_links 只读不确认。换档或 resync_required 先核对战局与原单。",
    inputSchema: waitInput,
    annotations: { readOnlyHint: true, openWorldHint: false }
  }, async (request, { signal }) => {
    if(accepting)return busy();
    const ledger=bridge.continuity;
    if(signal.aborted)return toolResult({status:"cancelled",data:{events:[],confirmation_advanced:false}},true);
    // Receipts predating tokens (and clients without a persistent ledger)
    // can carry a complete legacy position under next_wait. Never stitch a
    // position from different pages or let an inner scope shadow an outer one.
    const nested=request.next_wait;
    if(nested?.wait_token&&(request.wait_token!==undefined||request.since_revision!==undefined||request.event_cursor!==undefined))
      return toolResult({status:"invalid_request",data:{reason:"choose_wait_token_or_legacy_pair",confirmation_advanced:false}},true);
    if(nested&&(request.wait_token!==undefined||request.since_revision!==undefined||request.event_cursor!==undefined||
       (["level","session_id","player_id"] as const).some(k=>request[k]!==undefined&&nested[k]!==undefined&&request[k]!==nested[k])))
      return toolResult({status:"invalid_request",data:{reason:"conflicting_wait_positions",confirmation_advanced:false}},true);
    const level=request.level??nested?.level,session_id=request.session_id??nested?.session_id,
      player_id=request.player_id??nested?.player_id;
    const {since_revision,event_cursor}=nested??request;
    const token=request.next_wait?.wait_token??request.wait_token;
    const timeout_ms=request.timeout_ms??request.next_wait?.timeout_ms;
    const until_game_date=request.until_game_date??request.next_wait?.until_game_date;
    const watch=request.watch??request.next_wait?.watch;
    let args:WaitInput;
    if(token!==undefined){
      if(since_revision!==undefined||event_cursor!==undefined)
        return toolResult({status:"invalid_request",data:{reason:"choose_wait_token_or_legacy_pair"}},true);
      const resolved=ledger?.resolveWaitToken(token,timeout_ms);
      if(!resolved||(level!==undefined&&resolved.level!==level)||
         (session_id!==undefined&&session_id!==resolved.session_id)||
         (player_id!==undefined&&player_id!==resolved.player_id))
        return toolResult({status:"resync_required",data:{reason:"wait_token_scope_mismatch",events:[],
          confirmation_advanced:false,writes_allowed:false,hint:"从当前 session 或授权回执取 next_wait，重读未确认页。"}},true);
      args={...resolved,until_game_date,watch};
    }else{
      if(!session_id||!player_id||since_revision===undefined||event_cursor===undefined)
        return toolResult({status:"invalid_request",data:{reason:"wait_token_or_bound_pair_required"}},true);
      args={level,session_id,player_id,since_revision,event_cursor,timeout_ms:timeout_ms??45000,until_game_date,watch};
    }
    if(watch&&args.level!=="L0"&&!args.player_id.startsWith("p0-"))
      return toolResult({status:"invalid_request",data:{reason:"watch_requires_l0",confirmation_advanced:false,
        hint:"使用原 L0 next_wait 传入 watch。旧游标对需明确 level=L0，不混用两个流。"}},true);
    if (activeWaits >= 4)
      return toolResult({ status: "server_busy", data: { message: "Too many pending long polls." } }, true);
    activeWaits++;
    try {
      if(args.player_id.startsWith("p0-")){
        const result=continueObservation(await p0.waitForUpdate(args,signal),args);
        return toolResult({...attentionLinks(result,settings.toolMode==="full",true)},result.status!=="ok");
      }
      if(ledger?.hasScope && (!ledger.ready||!lite.waitReady)){
        const check=await lite.session(signal,bridge);
        if(check.status!=="ok"||check.data.writes_allowed!==true)
          return toolResult({...check,status:check.status==="ok"?"session_changed":check.status,
            data:{...check.data,confirmation_advanced:false,events:[],writes_allowed:false}},true);
      }
      const read=async()=>{
        // The ledger may still replay an unacknowledged page. Once it has
        // consumed that page, never start another native poll after a stop.
        if(ledger?.handback(args.session_id,args.player_id))
          return {status:"ok",session_id:args.session_id,player_id:args.player_id,revision:args.since_revision,
            data:{events:[],event_cursor:args.event_cursor,continue_from_cursor:args.event_cursor,
              wake_reason:"stop_requested",writes_allowed:false}};
        return lite.wait(args,signal);
      };
      const result=ledger?await ledger.wait(args,read):await read();
      const stop=ledger?.handback(args.session_id,args.player_id);
      // An undelivered page may have been captured before handback. Keep
      // its events and acknowledgement pair intact without recommending
      // another long wait or rearming the host's Goal.
      if(stop&&result.status==="ok"&&result.session_id===args.session_id&&result.player_id===args.player_id)
        return toolResult({...result,data:{...result.data,
          next_wait:undefined,
          stop_requested:{operation_id:stop.id,send_attempted:stop.sent,previously_confirmed:stop.confirmed},
          hint:"停止已请求。本页只读，勿续调经营或新增订单。按原号核实交还和在途，结束对应 Goal。"}});
      const continuation=continueObservation(pausedContinuation(result),args);
      return toolResult({...attentionLinks(settings.toolMode==="full"?continuation:quietContinuation(continuation),settings.toolMode==="full")},
        result.status==="resync_required"||result.status==="session_changed");
    } catch (error) {
      if(signal.aborted||(error instanceof PipeError&&error.status==="cancelled")){
        const stop=ledger?.handback(args.session_id,args.player_id);
        if(stop)return toolResult({status:"ok",session_id:args.session_id,player_id:args.player_id,
          data:{events:[],writes_allowed:false,wake_reason:"stop_requested",stop_requested:{
            operation_id:stop.id,send_attempted:stop.sent,previously_confirmed:stop.confirmed},
            hint:"已停止新增。按原号核对交还和在途，勿重发。"}});
        return toolResult({status:"cancelled",data:{events:[],hint:"等待取消。按原输入续查，不跳过未读页。"}},true);
      }
      return failedTool(error, settings);
    } finally {
      activeWaits--;
    }
  });
  layer.publish(catalog);
  if(hostAdmin){
    // This route belongs to the unified installation only. Keep it out of
    // the player binding, batch routes and delegated action inventory.
    const host={name:"ai_player_host_session",changes_state:true,mp_supported:false,
      diagnostic_only:false,scope:"local_host_only",method:"host_session",alias_of:null,
      ...(settings.toolMode==="full"?{}:{methods:["get_host_state","host_control"]})};
    catalog.mcp_tools.push(host);
    catalog.mcp_tool_count=catalog.mcp_tools.length;
  }
  return layer.routes;
}
