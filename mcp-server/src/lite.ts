import { warReceiptFields } from "./war-facts.js";
import { Delivery, gameDay, deadlineEvidence, nativeClockStalled, type Edge, type DeadlineCause } from "./l0-delivery.js";
import { setTimeout as delay } from "node:timers/promises";
import { isDeepStrictEqual } from "node:util";
import type { Settings } from "./config.js";
import { PipeClient, PipeError, WritePreflightError, gameProcessPresent, replyProcessId } from "./pipe-client.js";
import { buildId, multiplayer, singleplayer, type Response, type RequestArguments } from "./protocol.js";
import type {P0Scope} from "./continuity.js";
import { LiteSnapshot, type SnapshotScope } from "./lite-snapshot.js";
import { WaitWatch, WatchMemory, attentionAttributes, singleEvents, type WatchInput } from "./wait-watch.js";

type Row = Record<string,unknown>;
type Cursor = {since_revision:number;event_cursor:number};
type Wait = Cursor & {session_id:string;player_id:string;timeout_ms:number;level?:"L0";until_game_date?:string;watch?:WatchInput};
type Read = Pick<PipeClient,"request"|"close">;
type Recovery = { scan:LiteSnapshot; busy:boolean; reason:string };
type Context = {delivery?:Delivery;scope:SnapshotScope; seen:Set<string>; recovery?:Recovery; cursor?:Cursor;
  watchValues?:WatchMemory;interest?:(edge:Edge)=>boolean;blockedDeadline?:string;
  lastState?:string; lastStall?:boolean; popup?:boolean; lost:boolean;lastScanTo?:number};
type Envelope = {request_id?:string|null;protocol_version?:number;status:string;data:Row;session_id?:string|null; player_id?:string|null;
  country_id?:number|null; revision?:number;game_date?:string|null};
const uint=(n:unknown):n is number=>typeof n==="number" && Number.isSafeInteger(n) && n>=0;
const object=(v:unknown):v is Row=>!!v && typeof v==="object" && !Array.isArray(v);
const key=(s:string,p:string)=>JSON.stringify([s,p]);
const terminal=new Set(["game_not_loaded","session_changed","not_bound","multiplayer_unsupported"]);
const disconnected=new Set(["game_not_running","pipe_not_available","pipe_connection_lost",
  "pipe_connect_timeout","pipe_connect_failed","pipe_busy","pipe_access_denied","request_timeout"]);
const important=new Set(["research_completed","research_slot_idle","construction_completed",
  "construction_queue_idle","construction_failed","construction_outcome_unknown","survey_completed",
  "outpost_completed","colony_ship_completed","colonization_started","colonization_completed","fleet_arrived",
  "ship_completed","fleet_reinforced","waystation_completed","special_expansion_completed",
  "diplomatic_effect_observed","diplomatic_readback_lost","peace_settlement_readback","war_declared","war_joined","war_ended","war_participation_ended","survey_stalled","outpost_stalled",
  "colony_roster_removed","colony_roster_added","colony_ownership_changed","colony_occupation_changed","colony_control_changed","fleet_engaged","hostile_detected","system_under_attack",
  "diplomatic_proposal","peace_offered",
  "special_project_executing","special_project_completed","special_project_failed","special_project_outcome_unknown",
  "terraforming_executing","terraforming_completed","terraforming_interrupted",
  "strategic_heartbeat","tactical_heartbeat","game_clock_stalled","game_resumed"]);
const clockOnly=new Set(["game_paused","game_speed_changed","game_pause_source_changed"]);
const suppressed=new Set(["ship_idle","fleet_idle","construction_native_blocked"]);
// Explicitly recognize decision edges even if an older bridge omitted urgent.
// Ordinary urgent=true roster churn is not an L0 decision.
const decisions=new Set([
  "research_completed","research_slot_idle","research_cancelled","research_replaced","colonization_completed",
  "army_recruited","ship_completed","colony_ship_completed","survey_completed","outpost_completed",
  "special_expansion_completed","waystation_completed","fleet_reinforced",
  "attention_opened","attention_changed","attention_closed","attention_source_changed",
  "managed_event_pending","managed_event_closed","event_dialog_completed","event_choice_expired","pending_event",
  "diplomatic_effect_observed","diplomatic_readback_lost","peace_settlement_readback","diplomatic_proposal","peace_offered","hostile_detected","system_under_attack","fleet_engaged",
  "army_entered_combat","army_left_combat","fleet_control_lost","colony_roster_removed",
  "colony_ownership_changed","colony_occupation_changed","colony_control_changed",
  "severe_resource_shortage","strategic_heartbeat","tactical_heartbeat","game_clock_stalled","game_resumed"
]);
function decision(event:Row,type:string) {
  return ((event.order_id!=null || event.operation_id!=null) && (/_(?:completed|cancelled)$/u.test(type) || type==="fleet_arrived" ||
    ["completed","failed","cancelled"].includes(String(event.status)))) || event.critical===true || decisions.has(type) || type.startsWith("war_") ||
    /_(?:failed|stalled|interrupted|unconfirmed|outcome_unknown)$/u.test(type) ||
    event.status==="interrupted" || event.status==="outcome_unknown" ||
    (type==="resource_shortage" && (event.severity==="severe" ||
      (typeof event.monthly_net==="number" && event.monthly_net<0 &&
       typeof event.stockpile==="number" && event.stockpile<=-event.monthly_net)));
}
const attentionFields=["event","event_cursor","country_id","attention_id","kind","source","source_state","type",
  "event_reference","pending_candidate","subject_kind","subject_id","subject_fleet_id",
  "observed_hours","initial","opened","changed","closed","more_changes","available","complete","reason","review_method",
  "pending_changes","dropped_changes","unretained_prior_items","resync_required","expiry_hours","timed","special",
  "chain_key","event_chain_id","pinned","tracked","counter_key","counter_value","counter_max",
  "mission_id","mission_key","mission_status_raw","point_of_interest_id","point_key","has_location",
  "notification_id","message_type","event_instance_id","event_token","proposal_id","actor_id","project_id","project_key",
  "project_status_raw","site_id","astral_rift_id","war_id",
  "resource_key","area","situation_id","planet_id","colony_id","leader_id","system_id","fleet_id","army_id","target_country_id",
  "resolution_id","resolution_key","resolution_view","first_contact_id","ground_combat_id","deadline_hours","action_key","stage","position_id","faction_id",
  "network_id","spy_operation_id","history_index","operation_event_id",
  "federation_id","megastructure_id","diplomatic_view","resolutions","market","tech_key","agenda_key","civic_key","relic_key",
  "empire_choices","discoveries","ideology_id","species_id","pop_group_id","event_definition_id","dialog_option",
  ...attentionAttributes];
const edgeFields=[
  ...warReceiptFields,
  "subject_kind","subject_id","subject_fleet_id","open_on_binding","dialog_history_complete","dialog_step",
  "duplicate_native_path_observed","resolution_confirmed","causal_attribution","accepted","submitted",
  "chain_key","event_chain_id","selected","previous_pinned","previous_tracked","pinned","tracked",
  "situation_id","situation_key","approach_key","previous_approach_key","approach_change_confirmed","stage_before","stage_after",
  "recorded_option","requested_option","event_effect_observed","event_after_observed","event_cleanup_observed","next_event_token","refresh_event_token","selection_kind","event_still_open","selected_dialog_option","remaining_effects","no_execution_confirmed","preselection_scope","preselection_deferred","preselection_released","preselection_until_game_hour","deferred_ai_visits","native_deadline_game_hour","active_agreement_id","source_agreement_id","agreement_effect_observed","deal_id","trade_deal_registered","trade_settlement_callback","defender_war_goal_set","proposal_state","proposal_exact","proposal_actor_id","proposal_recipient_id","reply_source","war_start_day","settlement_time_source","end_day","attackers_surrendered","defenders_surrendered","settlement_attribution","recovery_required","recovery_action","original_fleet_id","original_ship_id","transport_order_id","remaining_effect","expected_version","observed_design_id","native_call_returned","base_design_id","recovered_from_unknown","last_replacement","partial_execution","reconciliation_result","execution_stage","relation_field","effect_observed","cause_verified","target_country_id","envoy_id","effect_before","effect_after","truce_before","truce_after","terms_confirmed","observed_terms","suppressed_conflicting_posts","arbitration_scope","target_fleet_id","charge_matches_quote","operation_id","operation_phase","operation_confirmed","completion_confirmed","cost_complete","cost_incomplete_reasons","event","event_cursor","event_instance_id","event_token","proposal_id","actor_id","recipient_id","war_id",
  "country_id","order_id","build_token","army_id","fleet_id","system_id","target_system_id","ship_id",
  "landing_order_id","landing_work_observed","landing_species_observed","planet_colonizing_observed",
  "landing_identity_conflict","ship_contribution_confirmed","ship_consumption_confirmed",
  "site_id","astral_rift_id","chapter","chapter_count","days_left_raw","native_order_id","native_order_active","site_completed","site_locked",
  "project_id","project_key","project_state","project_status_raw","research_area","native_research_queued","project_queue_index",
  "project_completion_confirmed","native_project_effects_returned","failure_confirmed","uplift_confirmed",
  "converted_population","uplifter_country_id","source_species_id","population_conversion_confirmed",
  "dual_project_observed","project_observation","downstream_result","same_country_project_reobserved",
  "project_operation_id","species_operation_id","uplifted_species_ids","uplifted_species_count","uplifted_species_ids_complete",
  "deposit_id","blocker_cleared","target_planet_class","planet_class","last_progress_raw","progress_needed_raw",
  "design_id","delivery_confirmed","construction_key","planet_id","target_planet_id","colony_id","queue_item_id","ground_combat_id","area","game_date",
  "status","state","do_not_retry","cancellation_confirmed","selection_confirmed","severity","stockpile",
  "monthly_net","resource_key","tech_key","from","to","requested_tech_key","transition","control_mode",
  "native_completed_level","pending_selection","replacement_state","action_key","script_key","our_side",
  "our_principal","peace_status","peace_status_perspective","war_end_confirmed","timeout_hours_raw",
  "pause_source","interval_days","elapsed_game_days","reason","urgent",
  "proposal_accepted","response_confirmed","same_country_colony_reobserved","same_country_fleet_reobserved",
  "completion_basis","construction_type","zone_slot_id","zone_id","previous_zone_id","previous_zone_key",
  "queue_id","decision_key","decision_effect_returned","builder_attribution_confirmed","deposit_id","blocker_cleared",
  "source_district_id","district_id","district_level_before","district_level_after","source_level_before","source_level_after",
  "old_building_id","new_building_id","building_key_confirmed","ruin_cleared",
  "paid_refit_count","verified_refit_count","physical_refit_confirmed","charge_confirmed","charge_raw",
  "game_speed","previous_game_speed","is_paused","game_clock_status","action","event_definition","species_id",
  "new_species_id","megastructure_id","megastructure_state","starbase_id","leader_id",
  "reinforcements_joined","reinforcements_ever_joined","queued_reinforcements_remaining","reinforcement_target_state",
  "original_ship_count","verified_ship_count","original_ships_at_primary","original_ships_unlocated","result_ship_count","additional_ship_count",
  "vivarium_critter_id","previous_vivarium_count","vivarium_count","critter_removed",
  "factory_ship_ids","factory_ship_ids_truncated","currently_verified_ship_count",
  "reinforcement_common_fleet_id","reinforcement_deliveries_witnessed","reinforcements_in_other_fleets",
  "previous_tech_key","pending_tech_key","replacement_design_id","building_id","carrier_id","landing_colony_id",
  "colony_carrier_ship_id","planet_controller_country_id","planet_owner_country_id","owner_country_id"
];
// A cancellation after payment has two distinct operation IDs. Reserve
// space for both and the strict refund verdict before projecting amounts.
const cancelFields=["event","event_cursor","operation_id","order_id","queue_id","queue_item_id",
  "cancel_operation_id","cancelled_by_operation_id","original_operation_id","cancelled_order_id","cancellation_confirmed",
  "refund_confirmed","refund_matches_reserved","refund_matches_debit","cancellation_scope","queue_delivery_conflict",
  "original_queue_source","original_queue_sequence","cancelled_queue_count","remaining_queue_count",
  "newly_cancelled_queue_count","all_items_cancelled","template_cancellation_observed","refund_scope",
  "template_cancelled_item_count","template_linked_item_count","template_unlinked_item_count","template_linkage_complete",
  "template_queue_conflicts","fleet_id","template_id",
  "refund_step","execution_stage","submitted","completion_confirmed","operation_phase","status","do_not_retry",
  "game_date","planet_id","refund_raw","stockpile_delta_raw","charge_matches_quote","charge_window",
  "reconciliation_result"];
// Long diplomatic terms and effect evidence must not consume the event and
// order identity budget. A trimmed row must still name the original query.
const ordinaryEdgeFields=Array.from(new Set(["event","event_cursor","country_id","operation_id","order_id",
  "operation_phase","status","do_not_retry","completion_confirmed","charge_confirmed","urgent",...edgeFields]));
const cancellationEdgeFields=Array.from(new Set([...cancelFields,...ordinaryEdgeFields]));
const journalCatalog={fields:new Set([...cancellationEdgeFields,...attentionFields]),events:new Set([
  ...important,...decisions,...clockOnly,...singleEvents,"resource_shortage","resource_shortage_resolved",
  "construction_queued","construction_cancelled","research_action_failed","research_control_changed","research_hold_blocked",
  "research_preference","research_preference_applied","research_readback","research_replacement_readback",
  "research_slot_changed","research_started","army_roster_added","army_roster_removed","army_disband_completed",
  "ship_design_added","ship_design_retired","economic_control_changed","event_choice_accepted","event_choice_forwarded",
  "event_choice_recorded","fleet_order_reconfirmed","excavation_progress","starbase_construction_cancelled",
  "planet_decision_cancelled","ship_cancelled","colony_ship_cancelled"])};
function compactEdge(event:Row):Row {
  // Repeated session and player identifiers live on the enclosing response.
  // event_cursor identifies the occurrence even for reused script/event IDs.
  const row:Row={};
  let bytes=0;
  const cancellation=event.cancellation_confirmed===true||event.event==="construction_cancelled"||
    event.event==="ship_cancelled"||event.event==="colony_ship_cancelled"||event.event==="starbase_construction_cancelled"||
    event.event==="planet_decision_cancelled"||event.event==="queue_item_cancelled"||event.event==="reinforcement_items_cancelled";
  const attention=typeof event.event==="string"&&event.event.startsWith("attention_");
  for(const k of attention?attentionFields:cancellation?cancellationEdgeFields:ordinaryEdgeFields) {
    if(!(k in event) || (event[k]==null&&!(cancellation&&(k==="refund_matches_debit"||k==="refund_raw"))))continue;
    const n=Buffer.byteLength(JSON.stringify({[k]:event[k]}));
    if(n>320 || bytes+n>1090) {row.readback_required=true;continue;}
    row[k]=event[k];
    bytes+=n;
  }
  if(object(event.last_replacement)) {
    const {state,do_not_retry,cancellation_confirmed,selection_confirmed}=event.last_replacement;
    const summary={state,do_not_retry,cancellation_confirmed,selection_confirmed};
    if(Buffer.byteLength(JSON.stringify(summary))<160)row.last_replacement=summary;
    else row.readback_required=true;
  }
  if(Buffer.byteLength(JSON.stringify(event))>1250) row.detail_omitted=true;
  return row;
}
const noEnd="本次等待结束。游戏暂停或没有新事件不代表任务结束或受阻，保留目标并使用返回的游标续等。";
const noReplay="优先核对当前状态和订单。历史缺口、旧回执或连接恢复均不构成补单依据。";
const blockedHint="未到目标日期，游戏时钟当前不前进。本次只读等待未修改暂停或速度；核对 pause_source 后由用户决定恢复或继续只读等待。";
const confirm="授权范围已变化或无法核实。停止写入，核对新会话与文明，未经用户确认不得重新绑定。";
const multiplayerHint="常规多人只读。隔离局仅 Host 明确授权后可用独立 P0 身份按动作核验。未知结果只查原单。";

function humanOrUnverified(r:Response):boolean {
  const d=r.data, fp=d.civilization_fingerprint;
  return ("is_human_controlled" in d && d.is_human_controlled!==false && !!r.player_id) ||
    d.is_human_controlled===true || (object(fp) && fp.is_human_controlled===true);
}

function lifecycle(d:Row):string {
  if (d.mode==="multiplayer" || d.is_multiplayer===true) return "multiplayer_unsupported";
  if (d.loading===true || d.game_clock_available===false || d.lifecycle_state==="loading") return "loading";
  if (d.is_paused===true) return "paused";
  if (d.game_clock_stalled===true || d.game_clock_status==="stalled") return "date_stalled";
  return d.is_paused===false || d.game_clock_status==="running" ? "running" : "unknown";
}
function scopeOf(r:Response):SnapshotScope|undefined {
  const {session_id,player_id,country_id,data}=r;
  if (!session_id || !player_id || !uint(country_id) || !/^[1-9]\d*$/u.test(String(data.session_generation))) return;
  const fp=data.civilization_fingerprint;
  if(object(fp) && (fp.bound===false || ("player_id" in fp && fp.player_id!==player_id) || fp.country_id!==country_id || fp.session_id!==session_id ||
    String(fp.session_generation)!==String(data.session_generation))) return;
  return {session_id,player_id,country_id,session_generation:String(data.session_generation),
    ...(object(fp)&&typeof fp.empire_name==="string"?{empire_name:fp.empire_name,founder_species:fp.founder_species}:{})};
}

function same(a:SnapshotScope,b:SnapshotScope) {
  return a.session_id===b.session_id && a.player_id===b.player_id && a.country_id===b.country_id &&
    a.session_generation===b.session_generation &&
    (a.empire_name===undefined || b.empire_name===undefined ||
      (a.empire_name===b.empire_name && isDeepStrictEqual(a.founder_species,b.founder_species)));
}
function abort(signal:AbortSignal) {
  if(signal.aborted) throw new PipeError("cancelled","Wait cancelled.");
}
function scopedEvent(raw:unknown,b:SnapshotScope):raw is Row & {event:string;event_cursor:number} {
  return object(raw) && typeof raw.event==="string" && uint(raw.event_cursor) &&
    raw.country_id===b.country_id && raw.session_id===b.session_id && raw.player_id===b.player_id &&
    (raw.session_generation===undefined || String(raw.session_generation)===b.session_generation);
}

// One instance per stdio server. There are no autonomous command producers.
// Legacy waits retain their original FIFO view. L0 has its own single-reader
// delivery ledger, independent of all observation and legacy wait receipts.
export class LiteRuntime {
  private contexts=new Map<string,Context>();
  private latest?:Response;
  private gamePid?:number;
  private offline=false;
  private readonly shutdown=new AbortController();
  private epoch=0;
  private readEpoch=0;
  private pairedReadScope?:string;
  private mp=false;
  private needsConfirmation=false;
  private lastCountry?:number;
  private sample?:{session:string;date:string;since:number;last:number;speed:number;advanced:boolean};

  // The native 60s timer deliberately stops during simulation work or a
  // render gap. Supplement it with repeated, scoped no-progress reports.
  // Never extrapolate across a loading screen, sleep, pause or lowest speed.
  private clock(r:Response) {
    const state=lifecycle(r.data), now=this.monotonic();
    const {session_id:session,game_date:date,data}=r;
    const speed=data.game_speed;
    if(state!=="running" || !session || !date || typeof speed!=="number" || speed<2 || speed>5) {
      this.sample=undefined;
      return state;
    }
    const old=this.sample;
    if(!old || old.session!==session || old.date!==date || old.speed!==speed || now-old.last>15_000) {
      const advanced=!!data.last_day_advance || (!!old && old.session===session && date>old.date);
      this.sample={session,date,since:now,last:now,speed,advanced};
      return state;
    }
    old.last=now;
    if(!old.advanced || now-old.since<60_000) return state;
    data.stall_evidence="unchanged_game_date";
    data.stalled_seconds=Math.floor((now-old.since)/1000);
    return "date_stalled";
  }
  constructor(private readonly settings:Settings,
    private readonly processPresent=gameProcessPresent,
    private readonly open:(s:Settings)=>Read=s=>new PipeClient(s),
    private readonly monotonic=()=>performance.now()) {}
  close(){this.stopListening();this.shutdown.abort();}
  get version() {return this.epoch;}
  get waitReady(){return !this.mp&&!this.offline&&!this.needsConfirmation&&!this.shutdown.signal.aborted;}
  // Read baselines also expire on control/visibility changes that leave the
  // writer and the event stream intact. Never cancel a wait for a cache reset.
  get readVersion(){return this.readEpoch;}
  resetReadScope(){this.readEpoch++;}
  invalidate(mp=this.mp) {
    this.stopListening(undefined,false);
    this.epoch++;
    this.resetReadScope();
    this.pairedReadScope=undefined;
    this.mp=mp;
    this.needsConfirmation=true;
    this.contexts.clear();
    this.sample=undefined;
    this.latest=undefined;
    this.lastCountry=undefined;
    this.offline=false;
  }
  private rejectMultiplayer(r?:Response,diagnostic=false):Envelope {
    this.invalidate(true);
    const p=r?.data.p0;
    const verified=!!(diagnostic&&r?.status==="ok"&&r.session_id&&r.data.build_id===buildId&&object(p)&&
      p.world_verified===true&&p.owner_verified===true&&p.members_verified===true&&p.ai_verified===true&&
      p.role==="host"&&p.player_id==="p0-"+r.session_id&&p.c===p.country_id&&uint(p.a)&&uint(p.b)&&uint(p.c)&&
      new Set([p.a,p.b,p.c]).size===3);
    const lifecycle=verified?"paired_experiment":"multiplayer_unsupported";
    return {status:diagnostic && r?.status==="ok"?"ok":"multiplayer_unsupported",
      session_id:r?.session_id??null,player_id:null,country_id:null,revision:r?.revision,game_date:r?.game_date,
      data:{mode:"multiplayer",is_multiplayer:true,mp_supported:false,writes_allowed:false,
        session_generation:r?.data.session_generation,route_b:r?.data.route_b,
        build_id:r?.data.build_id,experimental_eligibility:r?.data.experimental_eligibility,
        paired_read:r?.data.paired_read,auto_pair:r?.data.build_id===buildId?r.data.auto_pair:undefined,p0:r?.data.build_id===buildId?r.data.p0:undefined,
        next_wait:r?.data.next_wait,p0_operation_ids:r?.data.p0_operation_ids,p0_resume_pair:r?.data.p0_resume_pair,p0_stop:r?.data.p0_stop,
        paired_experiment:verified,
        lifecycle_state:lifecycle,wake_reason:lifecycle,
        requires_confirmation:!verified||!object(p)||p.authorized!==true,allow_historical_replay:false,events:[],
        hint:verified?"联机只用 data.p0 的 player_id、country_id 和本局 session_id。配对不授予经营权。已有接管先核对 goal_next、双方状态与原单，未交还时不要重开。":multiplayerHint}};
  }
  assertCurrent(epoch:number) {
    if(this.mp) throw new PipeError("multiplayer_unsupported",multiplayerHint);
    if(epoch!==this.epoch) throw new PipeError("session_changed",confirm);
  }
  // Never authorize an MP write via a cached single-player context.
  // Each P0 transaction has a fresh native preflight and a local queue fence.
  enterP0(epoch:number,r:Response,args:RequestArguments,world?:string):P0Scope{
    if(epoch!==this.epoch)throw new PipeError("session_changed",confirm);
    if(!multiplayer(r)){this.invalidate();throw new PipeError("multiplayer_unsupported","P0 requires an isolated MP session.");}
    if(!this.mp)this.invalidate(true);
    const p=r.data.p0,session=args.sessionId,player=args.playerId,c=args.parameters?.country_id;
    if(r.status!=="ok"||r.data.build_id!==buildId||r.data.mode!=="multiplayer"||r.data.is_multiplayer!==true||
       !session||r.session_id!==session||!player||player!=="p0-"+session||!uint(c)||
       !object(p)||p.player_id!==player||p.country_id!==c||p.role!=="host"||
       typeof p.world_id!=="string"||!p.world_id||(world!==undefined&&world!==p.world_id)||
       p.world_verified!==true||p.owner_verified!==true||p.members_verified!==true||p.ai_verified!==true||
       !uint(p.a)||!uint(p.b)||p.a===p.b||p.a===c||p.b===c||p.c!==c){
      this.invalidate(true);
      throw new PipeError("multiplayer_unsupported","P0 world, membership or authorized AI identity not verified.");
    }
    const binding=JSON.stringify([session,player,c,p.world_id,p.a,p.b,p.hold_operation_id,
      p.control_version,p.release_operation_id,p.connection_verified,p.authorized,p.hold_confirmed,
      Array.isArray(p.granted_methods)?[...p.granted_methods].sort():null]);
    if(this.pairedReadScope!==undefined&&this.pairedReadScope!==binding)this.resetReadScope();
    this.pairedReadScope=binding;
    return {session_id:session,player_id:player,country_id:c,world_id:p.world_id};
  }
  assertP0(epoch:number){
    if(!this.mp||epoch!==this.epoch||this.shutdown.signal.aborted)throw new PipeError("session_changed",confirm);
  }
  // A rejected request can itself contain a truncated session ID. Preserve
  // the listener only when the DLL independently returns the unchanged live
  // binding. The bad request is never corrected, retried or authorized.
  mismatchedRequest(r:Response,args:RequestArguments) {
    if(this.mp||this.offline||this.needsConfirmation||!this.latest||multiplayer(r)||
       r.data.build_id!==buildId||humanOrUnverified(r)||lifecycle(r.data)==="loading")return false;
    const current=scopeOf(r), prior=scopeOf(this.latest);
    return !!current&&!!prior&&same(prior,current)&&(
      (args.sessionId!==undefined&&args.sessionId!==current.session_id)||
      (args.playerId!==undefined&&args.playerId!==current.player_id));
  }
  // An acknowledged *submission* may still have an unknown game outcome.
  // A dropped pipe throws instead. Never infer either success or permission
  // to replay from the fact that a scoped native receipt arrived.
  pendingNativeOrder(r:Response,args:RequestArguments) {
    if(!this.waitReady||!this.latest||!args.changesState||!args.operationId||
       r.status!=="outcome_unknown"||r.data.build_id!==buildId||r.data.submitted!==true||
       r.data.do_not_retry!==true||r.data.operation_id!==args.operationId||
       r.session_id!==args.sessionId||r.player_id!==args.playerId||
       multiplayer(r)||humanOrUnverified(r)||lifecycle(r.data)==="loading")return false;
    const current=scopeOf(r),prior=scopeOf(this.latest);
    return !!current&&!!prior&&same(current,prior);
  }
  // The write preflight and the command use the same persistent pipe. The
  // bridge repeats all authorization checks on the simulation thread.
  authorize(r:Response,method:string,args:RequestArguments,epoch:number,matchedObserver=false) {
    if(multiplayer(r)) this.invalidate(true);
    this.assertCurrent(epoch);
    const observe=method==="observe_empire";
    const scope=scopeOf(r);
    const prior=this.latest && scopeOf(this.latest);
    if(singleplayer(r)&&this.mismatchedRequest(r,args))
      throw new WritePreflightError("invalid_request","request_scope_mismatch","request_scope_mismatch: 未提交。只读核对当前 session 的完整标识与原单，保留已有绑定。");
    // Stop remains available when the original writer has been recovered
    // by native get_session but a full L0 resync has not completed yet.
    const release=method==="set_empire_control_mode"&&args.parameters?.mode==="native"&&
      Object.keys(args.parameters).length===1&&r.data.build_id===buildId&&r.data.writer_resumed===true&&
      r.data.writes_allowed===true&&r.data.is_human_controlled===false;
    // Cancelling an in-flight read can drop the pipe and invalidate L0. A
    // freshly verified, native-owned observer can still be detached. Never
    // reuse this exception for game orders, changing empires or acquiring AI.
    const c=r.data.control_readback;
    const detach=method==="clear_observation"&&matchedObserver&&!Object.keys(args.parameters??{}).length&&
      r.data.build_id===buildId&&r.data.is_multiplayer===false&&r.data.is_human_controlled===false&&
      r.data.writes_allowed===true&&object(c)&&c.mode==="native"&&c.native_ai_suppressed===false&&
      c.object_overrides===false&&Array.isArray(c.managed_actions)&&!c.managed_actions.length&&
      object(c.full_strategy)&&c.full_strategy.active===false&&c.full_strategy.owner==="native"&&
      c.full_strategy.country_id===r.country_id&&c.full_strategy.new_orders_allowed_by_strategy===false&&
      c.full_strategy.fault===null&&(
        String(c.full_strategy.generation)===String(r.data.session_generation)||
        // sp_strategy::status returns two zeros when no strategy was acquired.
        (c.full_strategy.generation===0&&c.full_strategy.solo_control_version===0&&
          String(c.session_generation)===String(r.data.session_generation)));
    // A previous unknown outcome froze this writer. A fresh preflight alone
    // cannot authorize the next order, but must not destroy the saved cursor
    // either. A scoped session read runs the normal recovery scan.
    if(this.offline&&!this.needsConfirmation&&!observe&&!release&&!detach&&scope&&
       singleplayer(r)&&r.data.build_id===buildId&&r.data.writes_allowed===true&&
       scope.session_id===args.sessionId&&scope.player_id===args.playerId&&
       !humanOrUnverified(r)&&lifecycle(r.data)!=="loading"){
      const priorContext=this.contexts.get(key(scope.session_id,scope.player_id));
      if(priorContext?.lost&&same(priorContext.scope,scope))
        throw new WritePreflightError("resync_required","pending_session_recovery","未提交。先读 session 恢复原游标，按原号核对未决订单，勿重复下单。");
    }
    let reason:string|undefined;
    if(!singleplayer(r))reason="singleplayer_unverified";
    else if(!args.sessionId||r.session_id!==args.sessionId)reason="session_id_mismatch";
    else if(!/^[1-9]\d*$/u.test(String(r.data.session_generation)))reason="session_generation_unavailable";
    else if(lifecycle(r.data)==="loading")reason="session_loading";
    else if(humanOrUnverified(r))reason="ai_identity_unverified";
    else if(!observe){
      if(!scope||scope.player_id!==args.playerId)reason="observer_mismatch";
      else if(prior&&!same(prior,scope))reason="binding_changed";
      else if(!release&&!detach&&this.offline)reason="connection_not_recovered";
      else if(!release&&!detach&&this.needsConfirmation)reason="binding_confirmation_required";
      else if("writes_allowed" in r.data&&r.data.writes_allowed!==true)reason="writes_unavailable";
    }
    if(reason){
      this.invalidate();
      throw new WritePreflightError(r.status==="game_not_loaded"?"game_not_loaded":"session_changed",reason,confirm);
    }
    if(!observe && !detach && scope && this.contexts.get(key(scope.session_id,scope.player_id))?.recovery &&
       !(method==="set_empire_control_mode" && args.parameters?.mode==="native"))
      throw new WritePreflightError("resync_required","pending_readback","Readback pending. Verify current state before ordering.");
  }
  lost() {
    if(this.latest)this.gamePid=replyProcessId(this.latest)??this.gamePid;
    this.stopListening(undefined,false);
    this.epoch++;
    this.resetReadScope();
    this.sample=undefined;
    this.offline=true;
    // Freeze unconfirmed facts until a scoped reconnect verifies the same
    // identity. Never resume a partial scan or replay a command.
    const previous=(this.latest && scopeOf(this.latest))??this.contexts.values().next().value?.scope;
    const id=previous && key(previous.session_id,previous.player_id);
    const prior=id?this.contexts.get(id):undefined;
    this.contexts.clear();
    this.latest=undefined;
    if(previous && id) this.contexts.set(id,{scope:previous,cursor:prior?.cursor,delivery:prior?.delivery,
      watchValues:prior?.watchValues,interest:prior?.interest,seen:new Set(),lost:true});
  }
  private bind(r:Response) {
    const scope=scopeOf(r);
    if(!scope) return;
    const id=key(scope.session_id,scope.player_id);
    const old=this.contexts.get(id);
    if(old) {
      if(!same(old.scope,scope)) return;
      if(scope.empire_name!==undefined) old.scope=scope;
      return old;
    }
    const c:Context={scope,seen:new Set(),lost:this.offline};
    if(this.contexts.size>=8) {
      const first=this.contexts.keys().next().value!;
      this.stopListening(first);this.contexts.delete(first);
    }
    this.contexts.set(id,c);
    return c;
  }
  observed(r:Response) {
    if(r.status!=="ok") return;
    if(multiplayer(r)) {this.invalidate(true);return;}
    if(this.mp || humanOrUnverified(r)) {this.invalidate();return;}
    // A repeated observe can reuse the exact live binding. Its head is not
    // an acknowledgement of unread decisions, nor a completed recovery.
    const scope=scopeOf(r);
    const existing=scope && this.contexts.get(key(scope.session_id,scope.player_id));
    if(scope && existing && !existing.lost && !this.offline && !this.needsConfirmation &&
       same(existing.scope,scope)) {
      if(scope.empire_name!==undefined) existing.scope=scope;
      this.latest=r;
      this.lastCountry=scope.country_id;
      if(!existing.delivery && uint(r.data.event_cursor))existing.delivery=this.delivery(r.data.event_cursor,r.revision);
      existing.delivery?.sampleDate(r.game_date);
      if(this.settings.toolMode==="compact")this.watch(existing);
      return;
    }
    this.invalidate(false);
    const c=this.bind(r);
    if(!c) return;
    this.needsConfirmation=false;
    this.lastCountry=c.scope.country_id;
    this.latest=r;
    if(uint(r.data.event_cursor)) {
      // Continuity replays any persisted, unacknowledged page first. The
      // collector resumes after that page, not at the new observation head.
      const p=r.data.resume_pair;
      const resumed=object(p)&&uint(p.event_cursor)&&uint(p.since_revision)&&
        p.event_cursor<=r.data.event_cursor&&p.since_revision<=r.revision?
        {since_revision:p.since_revision,event_cursor:p.event_cursor}:undefined;
      c.cursor=resumed??{since_revision:r.revision,event_cursor:r.data.event_cursor};
      c.delivery=this.delivery(c.cursor.event_cursor,c.cursor.since_revision,!!resumed);
      c.delivery.sampleDate(r.game_date);
      if(this.settings.toolMode==="compact")this.watch(c);
    }
  }
  private startRecovery(c:Context,reason:string) {
    if(!c.recovery)this.resetReadScope();
    c.recovery??={scan:new LiteSnapshot(c.scope),busy:false,reason};
  }
  private async recover(c:Context,client:Read,signal:AbortSignal,deadline:number,onSample?:(r:Response)=>void) {
    const job=c.recovery!;
    if(job.busy) return {complete:false,reason:job.reason,readback_busy:true};
    job.busy=true;
    try {
      const version=this.epoch;
      const result=await job.scan.step({request:async(method,args)=>{
        this.assertCurrent(version);
        const r=await client.request(method,args);
        this.assertCurrent(version);
        abort(signal);
        const b=scopeOf(r);
        if(r.status==="ok" && b && same(c.scope,b))onSample?.(r);
        return r;
      }},signal,deadline);
      abort(signal);
      if(result.complete && c.recovery===job) {
        const id=key(c.scope.session_id,c.scope.player_id),flow=c.delivery,end=result.cursor_end;
        if(flow&&uint(end)){
          // One owner collects the journal. Capture changes made while the
          // live registry was scanned without moving a single receipt.
          const canCollect=!!onSample||(!this.foreground.has(id)&&!this.watching.has(id));
          if(canCollect&&!flow.full&&flow.collected<end&&performance.now()+125<deadline){
            const r=await this.pump(client,signal,version,c.scope,flow,c,0,deadline);
            if(terminal.has(r.status))throw new PipeError(r.status,confirm);
            if(r.status==="ok")onSample?.(r);
          }
          result.journal={through:end,collected:flow.collected,pending:flow.collected<end,
            confirmed:flow.confirmed,unread:flow.pending||flow.collected<end};
        }
        this.resetReadScope();
        c.recovery=undefined;
        c.lost=false;
        if(uint(result.cursor_end)) c.lastScanTo=result.cursor_end;
        if(this.settings.toolMode==="compact")this.watch(c);
      }
      return {reason:job.reason,...result};
    } catch(e) {
      if(e instanceof PipeError && !terminal.has(e.status) && !disconnected.has(e.status) && e.status!=="cancelled"){
        job.scan=new LiteSnapshot(c.scope);
        return {complete:false,reason:job.reason,error:e.status,detail:e.message};
      }
      throw e;
    } finally {job.busy=false;}
  }
  private async failure(error:unknown,signal:AbortSignal,deadline:number,args?:Wait):Promise<Envelope> {
    abort(signal);
    if(!(error instanceof PipeError) || !disconnected.has(error.status)) {
      if(!(error instanceof PipeError) || error.status!=="cancelled") this.invalidate();
      throw error;
    }
    this.lost();
    let present:boolean|undefined;
    // An inaccessible or busy pipe can belong to a running game hidden from
    // this process. Only an absent endpoint can corroborate process exit.
    const denied=error.status==="pipe_access_denied";
    const absent=error.status==="game_not_running"||error.status==="pipe_not_available";
    const known=this.gamePid;
    if(deadline-performance.now()>1700) present=await this.processPresent(signal,known);
    let exited=false;
    if(absent && present===false && deadline-performance.now()>1820) {
      await delay(120,undefined,{signal});
      present=await this.processPresent(signal,known);
      exited=present===false;
    }
    abort(signal);
    const state=exited?"game_process_exited":"temporarily_disconnected";
    return {status:state,session_id:args?.session_id??null,player_id:args?.player_id??null,
      revision:args?.since_revision,data:{lifecycle_state:state,process_running:exited?false:present===true?true:null,
        pipe_connected:false,pipe_status:error.status,wake_reason:denied?error.status:state,events:[],event_cursor:args?.event_cursor??null,
        process_evidence:exited?"confirmed_absent":present===true?"visible":"unconfirmed",
        access_denied:denied,writes_allowed:false,hint:exited?"游戏进程已退出。停止写入，结束本次游玩。":
          denied?"游戏管道拒绝访问。保留目标，核对当前加载的插件与其配套运行时和 MCP 路径，勿重发写操作。":
          present===true?"游戏进程可见，连接暂不可用。保留目标，重试只读会话核验。":
          "无法确认游戏进程状态。保留目标，重试只读会话核验。"}};
  }
  private async probe(client:Read,signal:AbortSignal,deadline:number,expected?:Wait):Promise<Envelope> {
    const prior=this.latest;
    const epoch=this.epoch;
    const prev=expected?this.contexts.get(key(expected.session_id,expected.player_id)):
      this.offline?this.contexts.values().next().value:undefined;
    const candidate=prev?.scope.country_id??this.lastCountry??prior?.country_id;
    const r=await client.request("get_session",{signal,deadline,
      parameters:candidate!=null?{fingerprint_country_id:candidate}:{}});
    abort(signal);
    this.gamePid=replyProcessId(r)??this.gamePid;
    const d=r.data;
    d.pipe_connected=true;
    d.process_running=true;
    if(multiplayer(r) || (this.mp && (expected || epoch!==this.epoch))) return this.rejectMultiplayer(r,!expected);
    if(r.status==="game_not_loaded") {
      const state=d.loading===true || d.main_menu===false?"loading":"returned_to_main_menu";
      this.invalidate();
      return {...r,data:{...d,lifecycle_state:state,wake_reason:state,writes_allowed:false,events:[],
        hint:state==="loading"?"正在切换或加载战局，等待只读核验。":"已退回主菜单，停止写入，结束本次游玩。"}};
    }
    if(!singleplayer(r) || humanOrUnverified(r)) {
      delete d.next_wait;
      this.invalidate();
      return {...r,status:r.status==="ok"?"session_changed":r.status,data:{...d,writes_allowed:false,
        requires_confirmation:true,lifecycle_state:"session_changed",events:[],hint:confirm}};
    }
    if(epoch===this.epoch && !expected) this.mp=false;
    const current=scopeOf(r);
    const change=epoch!==this.epoch || (expected && (r.session_id!==expected.session_id || r.player_id!==expected.player_id)) ||
      (!expected && !!prior && (prior.session_id!==r.session_id || (!!prior.player_id && prior.player_id!==r.player_id))) ||
      (r.player_id && !current) || (prev && (!current || !same(prev.scope,current)));
    const context=change || this.needsConfirmation?undefined:this.bind(r);
    const uncertain=this.needsConfirmation || !!change || (!!r.player_id && !context);
    const state=this.clock(r);
    const reconnect=!uncertain && (this.offline || context?.lost);
    if(epoch===this.epoch && (!expected || !prior || (prior.session_id===expected.session_id && prior.player_id===expected.player_id))) {
      this.latest=r;
      this.offline=false;
      if(uncertain) this.needsConfirmation=true;
      else if(r.country_id!=null) this.lastCountry=r.country_id;
    }
    d.game_state=state;
    d.lifecycle_state=uncertain?"session_changed":reconnect?"reconnected":state;
    if(uncertain || state==="multiplayer_unsupported") {
      if(epoch===this.epoch) this.invalidate();
      delete d.next_wait;
      d.writes_allowed=false;
      d.requires_confirmation=true;
      d.hint=confirm;
      d.events=[];
      d.wake_reason="session_changed";
      return {...r,status:expected?"session_changed":r.status};
    }
    if(state==="loading" || !context) d.writes_allowed=false;
    if(state==="loading") {
      delete d.next_wait;
      this.invalidate();
      return r;
    }
    if(context && !context.cursor && uint(d.event_cursor)) context.cursor={since_revision:r.revision,event_cursor:d.event_cursor};
    if(context && reconnect) this.startRecovery(context,"reconnected");
    const collected=context?.delivery?.collected??context?.cursor?.event_cursor??0;
    if(context && !context.recovery && context.cursor && uint(d.event_cursor) &&
        (d.event_cursor-Math.max(collected,context.lastScanTo??0)>128 || d.event_cursor<collected ||
          r.revision<context.cursor.since_revision))
      this.startRecovery(context,"cursor_expired");
    if(context?.recovery) {
      d.resync_required=true;
      d.resume_from=context.delivery?{event_cursor:context.delivery.confirmed,since_revision:context.delivery.revision}:context.cursor??null;
      if(context.cursor && uint(d.event_cursor) && d.event_cursor-collected>128) {
        const from=collected+1, to=d.event_cursor-128;
        d.history_gap={from,to,count:to-from+1,reason:"ring_overwritten"};
      }
      d.hint=noReplay+" 续等时使用断线前已消费的版本和游标，不跳到快照末尾。";
      try {
        const summary=await this.recover(context,client,signal,deadline);
        d.resync=summary;
        d.resync_required=!summary.complete;
        if(!summary.complete) d.writes_allowed=false;
      } catch(e) {
        if(!(e instanceof PipeError) || !terminal.has(e.status)) throw e;
        if(e.status==="multiplayer_unsupported") return this.rejectMultiplayer();
        if(epoch===this.epoch) this.invalidate();
        return {...r,status:"session_changed",data:{lifecycle_state:"session_changed",requires_confirmation:true,
          writes_allowed:false,hint:confirm,events:[],wake_reason:"session_changed"}};
      }
    }
    return r;
  }

  async session(cancel:AbortSignal,writer?:Read) {
    const signal=AbortSignal.any([cancel,this.shutdown.signal]);
    // Only the bound writer can read its own writes_allowed flag. A Lite
    // wait uses a separate pipe and has no authority to restore that flag.
    const client=writer??this.open(this.settings),deadline=performance.now()+45_000;
    const describe=(r:Envelope):Envelope=>({...r,data:{...r.data,mp_supported:false,
      is_multiplayer:multiplayer(r)?true:singleplayer({...r,status:"ok"})?false:null}});
    try {return describe(await this.probe(client,signal,deadline));}
    catch(e){return describe(await this.failure(e,signal,deadline));}
    finally{if(!writer) client.close();}
  }

  // Only this pump may ingest L0 journal positions. A waiting client takes
  // ownership after cancelling and joining the short background read.
  private readonly foreground=new Map<string,AbortController>();
  private readonly legacyWaits=new Map<AbortController,string>();
  private readonly watching=new Map<string,{abort:AbortController;task:Promise<void>}>();
  stopListening(id?:string,includeLegacy=true) {
    for(const [k,v] of this.watching)if(!id || k===id)v.abort.abort();
    for(const [k,v] of this.foreground)if(!id || k===id)v.abort();
    // A legacy waiter performs its own read-only reconnect probe following
    // a transport loss. Cancel it for actual handback, not for that probe.
    if(includeLegacy)for(const [ctl,k] of this.legacyWaits)if(!id || k===id)ctl.abort();
  }
  private delivery(cursor:number,revision:number,resume=false) {
    return new Delivery(cursor,revision,this.monotonic,e=>decision(e,e.event) ||
      ((e.event==="resource_shortage" || e.event==="resource_shortage_resolved")&&typeof e.resource_key==="string") ||
      (clockOnly.has(e.event) && e.pause_source==="event_popup" && e.event!=="game_speed_changed"),compactEdge,resume);
  }
  diagnostics(r:Response) {
    const b=scopeOf(r);
    const ctx=b && this.contexts.get(key(b.session_id,b.player_id));
    if(!b || !ctx || !same(b,ctx.scope) || !ctx.delivery || ctx.lost)
      return {delivery_latency_game_days:null,collection_to_response_ms:null,latency_reason:"no_matching_listener"};
    return {session_generation:b.session_generation,country_id:b.country_id,player_id:b.player_id,
      ...ctx.delivery.diagnostics(r.data.observed_event_cursor)};
  }
  private watch(c:Context) {
    const id=key(c.scope.session_id,c.scope.player_id),epoch=this.epoch;
    if(!c.delivery || c.lost || this.needsConfirmation || this.offline || this.mp ||
      this.contexts.get(id)!==c || this.shutdown.signal.aborted || this.foreground.has(id) || this.watching.has(id))return;
    const ctl=new AbortController(),signal=ctl.signal;
    const run=async()=>{
      await delay(350,undefined,{signal,ref:false});
      const client=this.open(this.settings);
      try {
        let idlePause=false;
        while(!signal.aborted && epoch===this.epoch && this.contexts.get(id)===c && !c.delivery!.full) {
          const before=performance.now();
          let r:Response;
          // Native pause/resume, popup and urgent edges wake the DLL's
          // condition variable immediately. Extend only a quiet paused read.
          const interval=idlePause?Math.min(6000,Math.max(1000,(this.settings.requestTimeoutMs??10000)-250)):1000;
          try {r=await this.pump(client,signal,epoch,c.scope,c.delivery!,c,interval,before+interval+800);}
          catch(e) {
            if(e instanceof PipeError && ["request_timeout","pipe_busy"].includes(e.status)){
              await delay(300,undefined,{signal,ref:false});continue;
            }
            throw e;
          }
          if(r.status!=="ok") {
            if(terminal.has(r.status))this.invalidate();
            return;
          }
          idlePause=r.data.is_paused===true&&r.data.wake_reason==="timeout"&&
            Array.isArray(r.data.events)&&!r.data.events.length;
          // No polling spin on immediate / busy or very noisy sources.
          if(performance.now()-before<80)await delay(80,undefined,{signal,ref:false});
        }
      } finally {client.close();}
    };
    const task=run().catch(e=>{
      if(signal.aborted || this.epoch!==epoch)return;
      if(e instanceof PipeError && terminal.has(e.status))this.invalidate();
      else this.lost();
    }).finally(()=>{if(this.watching.get(id)?.abort===ctl)this.watching.delete(id);});
    this.watching.set(id,{abort:ctl,task});
  }
  private async pump(client:Read,signal:AbortSignal,epoch:number,who:{session_id:string;player_id:string},
      flow:Delivery,ctx:Context|undefined,ms:number,deadline:number,foreground=false,
      capture?:(edge:Edge)=>boolean,returnUnread=false) {
    const id=key(who.session_id,who.player_id);
    abort(signal);this.assertCurrent(epoch);
    const r=await client.request("wait_for_update",{sessionId:who.session_id,playerId:who.player_id,
      parameters:{event_cursor:flow.collected,since_revision:flow.revision,timeout_ms:Math.max(100,Math.floor(ms)),
        ...(ms===0?{poll_only:true}:returnUnread?{return_unread:true}:{}),...(foreground?{foreground_wait:true}:{})},
      changesState:false,deadline,signal});
    abort(signal);this.assertCurrent(epoch);
    if(multiplayer(r)){this.invalidate(true);throw new PipeError("multiplayer_unsupported",multiplayerHint);}
    if(r.status!=="ok")return r;
    if(r.data.wake_reason==="disconnected")throw new PipeError("pipe_connection_lost","Disconnected wait.");
    const b=scopeOf(r);
    if(!b || humanOrUnverified(r) || b.session_id!==who.session_id || b.player_id!==who.player_id ||
       lifecycle(r.data)==="loading" || terminal.has(String(r.data.wake_reason)) ||
       (ctx && (this.contexts.get(id)!==ctx || !same(b,ctx.scope) || (ctx.delivery && ctx.delivery!==flow))))
      throw new PipeError("session_changed",confirm);
    const live=ctx??this.bind(r);
    if(!live || (live.delivery && live.delivery!==flow))throw new PipeError("session_changed",confirm);
    live.delivery=flow;
    this.latest??=r;
    this.lastCountry=b.country_id;
    flow.collect(r,(x):x is Edge=>scopedEvent(x,b),foreground?capture:live.interest);
    if(flow.gapEnd!==undefined && flow.gapEnd>(live.lastScanTo??0))this.startRecovery(live,"resync_required");
    return r;
  }
  private async waitL0(input:Wait,cancel:AbortSignal):Promise<Envelope> {
    const id=key(input.session_id,input.player_id),epoch=this.epoch;
    if(this.mp)return this.rejectMultiplayer();
    const prior=this.latest && scopeOf(this.latest);
    if(prior && key(prior.session_id,prior.player_id)!==id)
      return {status:"session_changed",data:{events:[],writes_allowed:false,requires_confirmation:true,hint:confirm}};
    if(this.foreground.has(id)||this.contexts.get(id)?.recovery?.busy)
      return {status:"server_busy",data:{reason:"wait_in_progress",events:[]}};
    const ctl=new AbortController();
    this.foreground.set(id,ctl);
    const signal=AbortSignal.any([cancel,this.shutdown.signal,ctl.signal]);
    const budget=Math.min(input.timeout_ms,50000),deadline=performance.now()+budget;
    const client=this.open({...this.settings,requestTimeoutMs:Math.max(12000,this.settings.requestTimeoutMs)});
    let c=this.contexts.get(id);
    const flow=c?.delivery??this.delivery(input.event_cursor,input.since_revision,true);
    const corrected=input.event_cursor!==flow.returned || (flow.retry && input.since_revision!==flow.retry.revision);
    const safe=()=>({event_cursor:flow.confirmed,since_revision:flow.revision});
    const until=input.until_game_date;
    const target=until!==undefined?gameDay(until):undefined;
    const latches=c?.watchValues??new WatchMemory();
    const watch=input.watch?new WaitWatch(input.watch,latches,journalCatalog):undefined;
    const observing=!!watch||target!=null;
    const pending=()=>observing?flow.wakePending(watch?.matchesEvent):flow.pending;
    let first=true,from=flow.collected;
    let startDate:string|undefined,observedDate:string|undefined,blocked:"paused"|"date_stalled"|undefined;
    const evidence=(cause:DeadlineCause,pauseSource?:unknown)=>{
      if(until===undefined)return undefined;
      const resolved:DeadlineCause=cause==="timeout"&&gameDay(observedDate)===null?"date_unavailable":cause;
      return deadlineEvidence(until,startDate,observedDate,resolved,
        {...(resolved==="paused"?{pause_source:pauseSource??null}:{}),
          ...(resolved==="date_stalled"?{game_clock_stalled:true}:{})});
    };
    try {
      const watcher=this.watching.get(id);
      if(watcher){watcher.abort.abort();await watcher.task;}
      abort(signal);this.assertCurrent(epoch);
      if(this.needsConfirmation || this.offline || c?.lost) {
        const live=await this.probe(client,signal,deadline,input);
        if(live.status!=="ok" || live.data.requires_confirmation)return live;
        return {...live,revision:input.since_revision,data:{...live.data,level:"L0",observed_revision:live.revision,
          observed_event_cursor:live.data.event_cursor,events:[],event_cursor:input.event_cursor,
          continue_from_cursor:input.event_cursor,wake_reason:"reconnected",allow_historical_replay:false,
          ...(until!==undefined?{deadline:deadlineEvidence(until,startDate??null,live.game_date,"resync_required")}:{})}};
      }
      flow.acknowledge(input.event_cursor,input.since_revision);
      from=flow.confirmed;
      if(c)c.interest=watch?.matchesEvent;
      let r:Response,days=0,scanUntil=0,reads=0,wake:string|undefined,reached=false;
      do {
        const before=performance.now(),left=deadline-before;
        const short=pending() || !!c?.recovery || !!scanUntil;
        // Prime explicit date/threshold requests with one journal snapshot.
        // Only game-clock-dependent conditions need an intermediate sample.
        const initial=first&&(target!=null||watch?.thresholds||watch?.unavailableOnly);
        first=false;
        const interval=(target!=null||watch?.needsEconomy)&&c?.lastState!=="paused"?1250:9000;
        const duration=short||initial?0:Math.min(interval,Math.max(100,left-Math.min(180,budget*0.1)));
        r=await this.pump(client,signal,epoch,input,flow,c,duration,
          Math.min(deadline,scanUntil || (short?before+1000:deadline)),true,watch?.matchesEvent,watch?.observesEdges);
        if(r.status!=="ok"){
          if(terminal.has(r.status))this.invalidate();
          return r;
        }
        c??=this.contexts.get(id);
        if(!c)throw new PipeError("session_changed",confirm);
        c.interest=watch?.matchesEvent;
        c.watchValues=latches;
        if(uint(r.data.game_days_advanced))days+=r.data.game_days_advanced;
        const rawState=this.clock(r),native=rawState==="date_stalled"&&nativeClockStalled(r.data);
        // With a date deadline, the local unchanged-date heuristic is not a
        // native stall confirmation. Keep observing until the native clock
        // advances, a native flag/event arrives, or the wall-clock budget ends.
        const state=target!==undefined&&rawState==="date_stalled"&&!native?"running":rawState;
        const popup=state==="paused" && r.data.pause_source==="event_popup";
        if(gameDay(r.game_date)!==null){startDate??=r.game_date as string;observedDate=r.game_date as string;}
        if(popup && !c.popup)wake="event_popup";
        if(c.lastState==="paused" && state==="running")wake="game_resumed";
        if(c.lastState!==state && state==="date_stalled")wake="date_stalled";
        if(c.lastState==="date_stalled" && state==="running" &&
           (target===undefined || (c.lastStall===true && rawState==="running")))wake="date_advanced";
        c.lastState=state;c.lastStall=state==="date_stalled"&&native;c.popup=popup;
        if(!flow.retry&&!c.recovery)watch?.observeClock(r);
        if(watch?.needsEconomy&&!wake&&!pending()&&!c.recovery&&performance.now()+100<deadline){
          const scope=c.scope;
          await watch.sample(r,async(offset,limit)=>{
            abort(signal);this.assertCurrent(epoch);
            const q=await client.request("get_economy",{sessionId:scope.session_id,playerId:scope.player_id,
              parameters:{offset,limit},changesState:false,signal,deadline});
            abort(signal);this.assertCurrent(epoch);
            const b=scopeOf(q);
            if(multiplayer(q)){this.invalidate(true);throw new PipeError("multiplayer_unsupported",multiplayerHint);}
            if(q.status==="ok"&&(!b||!same(scope,b)||humanOrUnverified(q)||
              ("country_id" in q.data&&q.data.country_id!==scope.country_id)||lifecycle(q.data)==="loading"))
              throw new PipeError("session_changed",confirm);
            return q;
          });
        }
        if(target!=null){
          // Observe the native date only. Never resume the clock or change pause.
          const seen=gameDay(r.game_date);
          if(seen!==null&&seen>=target){reached=true;c.blockedDeadline=undefined;break;}
          if(state==="paused"||state==="date_stalled"){
            blocked=state==="date_stalled"?"date_stalled":"paused";
            const mark=JSON.stringify([target,r.game_date,state,r.data.pause_source]);
            // Notify once immediately. Copying the continuation while the
            // clock is still stopped must not create a model polling loop.
            if(c.blockedDeadline!==mark){c.blockedDeadline=mark;break;}
          }else{blocked=undefined;c.blockedDeadline=undefined;}
        }else c.blockedDeadline=undefined;
        if(flow.collected<flow.head && !flow.full) {
          // Drain sparse archive pages AND the contiguous suffix before
          // spending the remaining budget on the live registry scan.
          scanUntil||=Math.min(deadline,performance.now()+750);
          if(++reads<10 && performance.now()+125<scanUntil)continue;
        }
        if(short || flow.retry || pending() || wake || c.recovery || watch?.triggered ||
           watch?.unavailableOnly || performance.now()+165>=deadline)break;
        if(performance.now()-before<20)await delay(Math.min(40,Math.max(0,deadline-performance.now())),undefined,{signal});
      } while(performance.now()<deadline);
      let responseDate=r.game_date;
      const resync=c.recovery?await this.recover(c,client,signal,Math.min(deadline,performance.now()+600),sample=>{
        responseDate=sample.game_date;
        flow.sampleDate(responseDate);
      }):undefined;
      abort(signal);this.assertCurrent(epoch);
      if(this.contexts.get(id)!==c || c.delivery!==flow)throw new PipeError("session_changed",confirm);
      if(typeof responseDate==="string"&&gameDay(responseDate)!==null)observedDate=responseDate;
      const retry=flow.retry;
      const page=flow.page(responseDate,flow.revision,watch?.matchesEvent);
      const events=page.events as Row[];
      const report=watch?.result(events,from,flow.matchedCursors(watch.matchesEvent));
      if(events.some(e=>e.event==="managed_event_pending"))wake="managed_event_pending";
      else if(events.some(e=>e.pause_source==="event_popup"))wake="event_popup";
      else if(!wake&&report?.matches.length)wake="watch_matched";
      else if(!wake&&watch?.unavailableOnly)wake="watch_unavailable";
      else if(!wake&&events.length&&(!observing||events.some(e=>!String(e.event).endsWith("_heartbeat"))))wake=events.every(e=>String(e.event).endsWith("_heartbeat"))?
        String(events.at(-1)!.event):"urgent_event";
      const reason=resync || page.history_gap?"resync_required":wake??(reached?"game_date_reached":blocked?"game_date_blocked":"timeout");
      const d=r.data;
      const cause:DeadlineCause=reason==="resync_required"?"resync_required":reason==="timeout"?"timeout":
        reason==="game_date_reached"?"reached":reason==="game_date_blocked"?(blocked??"paused"):
        reason==="date_stalled"?"date_stalled":"attention";
      const dl=evidence(cause,d.pause_source);
      return {status:"ok",request_id:r.request_id,protocol_version:r.protocol_version,
        session_id:r.session_id,player_id:r.player_id,country_id:r.country_id,game_date:responseDate,
        revision:retry?.revision??flow.revision,
        data:{level:"L0",session_generation:d.session_generation,lifecycle_state:c.lastState,
          is_paused:d.is_paused,pause_source:d.pause_source,game_speed:d.game_speed,at_war:d.at_war,
          game_days_advanced:days,wake_reason:reason,quiet:reason==="timeout"||reason==="game_date_reached",wait_budget_ms:budget,
          ...(dl?{deadline:dl}:{}),
          ...(report?{watch:report}:{}),
          ...page,observed_event_cursor:flow.head,observed_revision:flow.revision,
          has_more_events:page.has_more_events || flow.head>Number(page.event_cursor),
          ...(corrected?{cursor_corrected:true,requested_cursor:input.event_cursor,resumed_from:flow.confirmed}:{}),
          ...(retry?{response_retry:true}:{}),allow_historical_replay:false,
          resync_required:resync?.complete===false,
          ...(resync?{resync:{...resync,atomic:false},hint:noReplay,...(resync.complete?{}:{writes_allowed:false})}:{}),
          ...(reason==="timeout"?{hint:noEnd}:reason==="game_date_blocked"?{hint:blockedHint}:{})}};
    } catch(e) {
      if(this.mp)return this.rejectMultiplayer();
      if(this.epoch!==epoch || (e instanceof PipeError && terminal.has(e.status))){
        if(this.epoch===epoch)this.invalidate();
        return {status:"session_changed",data:{events:[],requires_confirmation:true,writes_allowed:false,hint:confirm}};
      }
      abort(signal);
      if(e instanceof PipeError && e.status==="request_timeout"){
        const dl=evidence("timeout");
        const retry=input.event_cursor===flow.confirmed?input.since_revision:flow.revision;
        return {status:"ok",session_id:input.session_id,player_id:input.player_id,country_id:c?.scope.country_id,
          revision:retry,game_date:observedDate,
          data:{...safe(),level:"L0",events:[],continue_from_cursor:flow.confirmed,
            since_revision:retry,read_status:"request_timeout",session_generation:c?.scope.session_generation,
            ...(watch?{watch:watch.result([],from,[],false)}:{}),
            wake_reason:dl?.met?"game_date_reached":"timeout",
            has_more_events:flow.pending || flow.head>flow.collected,resync_required:!!c?.recovery,
            ...(dl?{deadline:dl}:{}),hint:noEnd}};
      }
      return await this.failure(e,AbortSignal.any([cancel,this.shutdown.signal]),deadline,{...input,...safe()});
    } finally {
      client.close();
      if(this.foreground.get(id)===ctl)this.foreground.delete(id);
      if(c&&!ctl.signal.aborted&&epoch===this.epoch&&(!cancel.aborted||this.settings.toolMode==="compact"))this.watch(c);
    }
  }

  async wait(input:Wait,cancel:AbortSignal):Promise<Envelope> {
    if(input.level==="L0")return this.waitL0(input,cancel);
    if(this.mp) return this.rejectMultiplayer();
    const args={...input,timeout_ms:Math.min(50_000,input.timeout_ms)};

    const ctl=new AbortController();
    const signal=AbortSignal.any([cancel,this.shutdown.signal,ctl.signal]);
    const deadline=performance.now()+args.timeout_ms;
    const startedEpoch=this.epoch;
    const client=this.open({...this.settings,requestTimeoutMs:Math.max(12_000,this.settings.requestTimeoutMs)});
    this.legacyWaits.set(ctl,key(args.session_id,args.player_id));
    let context=this.contexts.get(key(args.session_id,args.player_id));
    // A read or write receipt observes the head, it does not acknowledge unread events.
    // Keep the earlier caller cursor for retries. Scope is the exact session and player.
    // Keep the last effective clock classification for the request-timeout
    // receipt. A local heuristic must not surface as a native stall there.
    let lastObservedState=context?.lastState;
    let lastObservedNativeStall=context?.lastStall===true;
    const delivered=context?.cursor;
    const clamped=!!delivered && args.event_cursor>delivered.event_cursor;
    if(delivered && clamped) {
      args.event_cursor=delivered.event_cursor;
      args.since_revision=delivered.since_revision;
    }
    // Never substitute the new session's cursor on a retry of the old scope.
    const inspect=async(reason:string):Promise<Envelope>=>{
      const live=await this.probe(client,signal,deadline,args);
      if(live.status!=="ok" || live.data.requires_confirmation) return live;
      if(reason==="session_changed") {
        if(this.epoch===startedEpoch) this.invalidate();
        return {...live,status:"session_changed",data:{...live.data,lifecycle_state:"session_changed",
          requires_confirmation:true,writes_allowed:false,events:[],wake_reason:"session_changed",hint:confirm}};
      }
      return {...live,revision:args.since_revision,data:{...live.data,
        observed_event_cursor:live.data.event_cursor,event_cursor:args.event_cursor,
        observed_revision:live.revision,events:[],wake_reason:live.data.lifecycle_state==="reconnected"?"reconnected":reason}};
    };
    const until=input.until_game_date;
    const target=until!==undefined?gameDay(until):undefined;
    let startDate:string|undefined,observedDate:string|undefined,blocked:"paused"|"date_stalled"|undefined;
    const note=(date:unknown)=>{
      if(gameDay(date)===null)return;
      const d=date as string;
      startDate??=d;
      observedDate=d;
    };
    const evidence=(cause:DeadlineCause,pauseSource?:unknown)=>{
      if(until===undefined)return undefined;
      const resolved:DeadlineCause=cause==="timeout"&&gameDay(observedDate)===null?"date_unavailable":cause;
      return deadlineEvidence(until,startDate,observedDate,resolved,
        {...(resolved==="paused"?{pause_source:pauseSource??null}:{}),
          ...(resolved==="date_stalled"?{game_clock_stalled:true}:{})});
    };
    try {
      if(this.needsConfirmation || context?.lost || this.offline || context?.recovery) return await inspect("resync");
      let rev=args.since_revision, cursor=args.event_cursor, days=0;
      let last:Response|undefined, historyGap:Row|undefined, resync:Row|undefined;
      let skipped=0, duplicates=0, recoveredPage=false;
      const batch=new Map<string,Row>();
      let state=context?.lastState, stalledByNative=context?.lastStall===true, popup=context?.popup??false;
      const poll=async(from:number,version:number,ms:number)=>{
        this.assertCurrent(startedEpoch);
        const reply=await client.request("wait_for_update",{
        sessionId:args.session_id,playerId:args.player_id,parameters:{
          since_revision:version,event_cursor:from,timeout_ms:Math.max(100,Math.floor(ms)),foreground_wait:true
        },signal,deadline});
        if(multiplayer(reply)) this.invalidate(true);
        this.assertCurrent(startedEpoch);
        return reply;
      };
      const finish=(reason:string):Envelope=>{
        abort(signal);
        const current=last?.data??{};
        const emitted:Row[]=[];
        let limited=false;
        let bytes=0;
        if(context) {
          for(const [id,source] of batch) {
            if(context.seen.has(id)) {duplicates++;continue;}
            const event=source;
            // Only commit IDs actually delivered. A second wait can read the tail
            // from the native journal even when it shares the same revision.
            const eventSize=Buffer.byteLength(JSON.stringify(event));
            if(emitted.length && bytes+eventSize>12000 && uint(event.event_cursor)) {
              cursor=event.event_cursor-1;
              limited=true;
              break;
            }
            context.seen.add(id);
            if(context.seen.size>512) context.seen.delete(context.seen.values().next().value!);
            if(eventSize>12000) {
              const compact:Row={...compactEdge(source),detail_omitted:true,readback_required:true};
              if(typeof source.event_id==="string" && source.event_id.length<256) compact.event_id=source.event_id;
              emitted.push(compact);
              bytes+=Buffer.byteLength(JSON.stringify(compact));
            } else {
              emitted.push(event);
              bytes+=eventSize;
            }
          }
          if(!context.cursor || cursor>=context.cursor.event_cursor || resync)
            context.cursor={event_cursor:cursor,since_revision:rev};
          context.lastState=state;
          context.lastStall=stalledByNative;
          context.popup=popup;
        }
        const quiet=reason==="timeout"||reason==="game_date_reached";
        // The native overflow reply includes stale research areas. The separate
        // scoped scan provides the fresh readback, so do not echo that payload.
        const {areas:_,events:__,recovered_critical:___,recovery_through:____,...clock}=current;
        // `stall_evidence`/`stalled_seconds` are produced only by the local
        // unchanged-date heuristic. A date-deadline wait must not return them
        // as if the native clock had confirmed a stall.
        if(target!==undefined){delete clock.stall_evidence;delete clock.stalled_seconds;}
        const cause:DeadlineCause=reason==="resync_required"?"resync_required":reason==="timeout"?"timeout":
          reason==="game_date_reached"?"reached":reason==="game_date_blocked"?(blocked??"paused"):
          reason==="date_stalled"?"date_stalled":"attention";
        const dl=evidence(cause,current.pause_source);
        if(recoveredPage && historyGap) {
          historyGap.to=cursor;
          historyGap.count=Math.max(0,cursor-Number(historyGap.from)+1);
          historyGap.recovered_critical_count=emitted.length;
        }
        return {...last,status:"ok",session_id:args.session_id,player_id:args.player_id,revision:rev,
          data:{...clock,lifecycle_state:state??"unknown",wake_reason:reason,
            event_cursor:cursor,continue_from_cursor:cursor,since_revision:args.since_revision,game_days_advanced:days,events:emitted,
            ...(clamped?{cursor_corrected:true,requested_cursor:input.event_cursor,resumed_from:args.event_cursor}:{}),
            aggregated_count:skipped,duplicates_filtered:duplicates,quiet,wait_budget_ms:args.timeout_ms,
            ...(dl?{deadline:dl}:{}),
            ...(limited || recoveredPage?{has_more_events:true,continue_from_cursor:cursor}:{}),
            resync_required:resync?.complete===false,...(resync?{resync,history_gap:historyGap??null,
              allow_historical_replay:false,hint:noReplay,...(resync.complete?{}:{writes_allowed:false})}:{}),
            ...(reason==="timeout"?{hint:noEnd}:reason==="game_date_blocked"?{hint:blockedHint}:{})}};
      };
      do {
        abort(signal);
        const remaining=deadline-performance.now();
        if(last && remaining<165) break;
        const before=performance.now();
        const duration=Math.min(9000,Math.max(100,remaining-Math.min(180,args.timeout_ms*0.1)));
        let r=await poll(cursor,rev,duration);
        abort(signal);
        if(terminal.has(r.status) || terminal.has(String(r.data.wake_reason))) return await inspect("session_changed");
        if(r.status!=="ok") return r;
        if(r.data.wake_reason==="disconnected") throw new PipeError("pipe_connection_lost","Disconnected wait.");
        const b=scopeOf(r);
        if(!b || b.session_id!==args.session_id || b.player_id!==args.player_id ||
          (context && !same(context.scope,b))) return await inspect("session_changed");
        context??=this.bind(r);
        if(!context) return await inspect("session_changed");
        note(r.game_date);
        if(!this.latest) this.latest=r;
        if(this.lastCountry===undefined) this.lastCountry=b.country_id;
        const validate=(reply:Response,from:number)=>{
          const live=scopeOf(reply);
          if(!live || !same(context!.scope,live)) throw new PipeError("session_changed","Scope changed during event readback.");
          const d=reply.data;
          if(!uint(d.event_cursor) || !Array.isArray(d.events)) throw new PipeError("invalid_pipe_response","Missing event cursor.");
          let at=from;
          let gap=d.resync_required===true || d.wake_reason==="resync_required";
          for(const event of d.events) {
            if(!scopedEvent(event,live) || event.event==="session_changed") throw new PipeError("session_changed","Unscoped event.");
            if(event.event_cursor<=at) continue;
            if(event.event_cursor!==at+1) gap=true;
            at=event.event_cursor;
          }
          return !gap && at===d.event_cursor;
        };
        let origin=cursor;
        let rows:Row[]=[];
        if(r.data.resync_required===true && Array.isArray(r.data.recovered_critical) &&
            (r.data.recovered_critical.length || uint(r.data.recovery_through))) {
          // Preserve old decision edges *before* the contiguous suffix. Never
          // treat these sparse rows as proof that intervening history is complete.
          const through=r.data.recovery_through, end=r.data.event_cursor;
          if(!uint(through) || !uint(end) || through<=cursor || through>=end)
            throw new PipeError("invalid_pipe_response","Invalid recovery cursor.");
          let previous=cursor;
          for(const e of r.data.recovered_critical) {
            if(!scopedEvent(e,b) || e.critical!==true || e.event_cursor<=previous || e.event_cursor>through)
              throw new PipeError("session_changed","Invalid recovered decision scope.");
            rows.push(e);
            previous=e.event_cursor;
          }
          recoveredPage=true;
          historyGap={from:cursor+1,to:through,reason:"ring_overwritten",
            critical_lost_through:r.data.critical_lost_through??null};
          r={...r,data:{...r.data,event_cursor:through}};
          if((context.lastScanTo??0)<through) {
            this.startRecovery(context,"resync_required");
            resync=await this.recover(context,client,signal,deadline);
          } else resync={complete:true,reason:"prior_readback",cursor_end:context.lastScanTo};
        } else if(!validate(r,cursor) || r.revision<rev) {
          // Fetch the recoverable suffix before scanning live state. The
          // ring can move during a retry, so recompute its lower bound.
          const start=cursor;
          let end=Number(r.data.event_cursor);
          let floor=start;
          origin=end;
          for(let i=0;i<5 && end>start && deadline-performance.now()>150;i++) {
            const from=Math.max(start,end-128,floor);
            if(from>=end) break;
            const tail=await poll(from,r.revision,100);
            abort(signal);
            if(terminal.has(tail.status)) return await inspect("session_changed");
            if(tail.status!=="ok") return tail;
            if(validate(tail,from)) {r=tail;origin=from;rows=r.data.events as Row[];note(tail.game_date);break;}
            if(tail.data.event_cursor===end) floor=from+Math.ceil((end-from)/2);
            r=tail;
            end=Number(tail.data.event_cursor);
            origin=end;
          }
          if(origin>start) historyGap={from:start+1,to:origin,count:origin-start,reason:"cursor_expired_or_unavailable"};
          this.startRecovery(context,"resync_required");
          resync=await this.recover(context,client,signal,deadline);
        } else rows=r.data.events as Row[];
        const d=r.data;
        let wake:string|undefined;
        const nowRawState=this.clock(r);
        const nowNativeStall=nowRawState==="date_stalled"&&nativeClockStalled(r.data);
        // The local unchanged-date hint is not native stall confirmation for a
        // date-deadline wait. Treat it like a still-running clock and do not
        // wake with date_stalled/date_advanced from that heuristic.
        const nowState=target!==undefined&&nowRawState==="date_stalled"&&!nowNativeStall?"running":nowRawState;
        const nowPopup=nowState==="paused" && d.pause_source==="event_popup";
        if(nowPopup && !popup) wake="event_popup";
        if(state==="paused" && nowState==="running") wake="game_resumed";
        if(state!==nowState && nowState==="date_stalled") wake="date_stalled";
        if(state==="date_stalled" && nowState==="running" &&
           (target===undefined || (stalledByNative && nowRawState==="running"))) wake="date_advanced";
        state=nowState;
        stalledByNative=nowState==="date_stalled"&&nowNativeStall;
        lastObservedState=state;
        lastObservedNativeStall=stalledByNative;
        popup=nowPopup;
        for(const event of rows) {
          const n=Number(event.event_cursor);
          const id=String(event.event_id??[args.session_id,args.player_id,n].join("/"));
          if(n<=origin || context.seen.has(id) || batch.has(id)) {duplicates++;continue;}
          origin=n;
          const type=String(event.event);
          const popupEdge=clockOnly.has(type) && event.pause_source==="event_popup" && type!=="game_speed_changed";
          const critical=decision(event,type);

          if((clockOnly.has(type) && !popupEdge) || suppressed.has(type)) {skipped++;continue;}
          const valuable=critical || important.has(type) || popupEdge || event.urgent===true;
          if(!valuable && type!=="colonization_started" && type!=="construction_queued") {skipped++;continue;}
          if(valuable) {
            if(type==="managed_event_pending") wake="managed_event_pending";
            else if(popupEdge) wake="event_popup";
            else if(type==="game_resumed") wake="game_resumed";
            else if(type==="game_clock_stalled") wake="date_stalled";
            else if(type==="strategic_heartbeat" || type==="tactical_heartbeat") wake??=type;
            else if(!wake || wake.endsWith("_heartbeat")) wake="urgent_event";
          }
          batch.set(id,{...event,event_id:id});
        }
        cursor=Number(d.event_cursor);rev=r.revision;last=r;
        if(uint(d.game_days_advanced)) days+=d.game_days_advanced;
        if(resync) return finish("resync_required");
        if(wake) return finish(wake);
        if(target!=null){
          // Observation only: the native date decides `met`; this wait never
          // resumes a paused clock, changes speed, or submits an order.
          const observed=gameDay(observedDate);
          if(observed!==null&&observed>=target) return finish("game_date_reached");
          if(nowState==="paused"||nowState==="date_stalled"){
            blocked=nowState==="date_stalled"?"date_stalled":"paused";
            return finish("game_date_blocked");
          }
        }
        
        // No hot loop if an older DLL or a busy host responds immediately.
        if(performance.now()-before<20) await delay(Math.min(40,Math.max(0,deadline-performance.now())),undefined,{signal});
      } while(performance.now()<deadline);
      return finish("timeout");
    } catch(e) {
      if(this.mp || (e instanceof PipeError && e.status==="multiplayer_unsupported")) return this.rejectMultiplayer();
      if(e instanceof PipeError && terminal.has(e.status)) {
        try {return await inspect("session_changed");} catch(probeError){e=probeError;}
      }
      if(e instanceof PipeError && e.status==="request_timeout" && performance.now()>=deadline-10) {
        // Expiring a client budget (including a 100ms request) is not
        // evidence of a broken pipe or game exit. Keep the caller cursor.
        const dl=evidence("timeout");
        return {status:"ok",session_id:args.session_id,player_id:args.player_id,revision:args.since_revision,
          data:{wake_reason:dl?.met?"game_date_reached":"timeout",quiet:true,
            lifecycle_state:(target!==undefined && lastObservedState==="date_stalled" && !lastObservedNativeStall)
              ?"running":lastObservedState??"unknown",
            event_cursor:args.event_cursor,events:[],...(dl?{deadline:dl}:{}),hint:noEnd,wait_budget_ms:args.timeout_ms}};
      }
      const failure=await this.failure(e,signal,deadline,args);
      if(failure.status==="temporarily_disconnected" && failure.data.access_denied!==true && deadline-performance.now()>2300) {
        // One bounded recovery probe is independent of the failed socket.
        // No mutations or validation of a new binding can be replayed here.
        await delay(200,undefined,{signal});
        const fresh=this.open(this.settings);
        try {
          const live=await this.probe(fresh,signal,deadline,args);
          if(live.status!=="ok" || live.data.requires_confirmation) return live;
          return {...live,revision:args.since_revision,data:{...live.data,observed_revision:live.revision,
            observed_event_cursor:live.data.event_cursor,event_cursor:args.event_cursor,events:[],
            wake_reason:"reconnected",connection_events:["temporarily_disconnected","reconnected"]}};
        } catch(next) {
          abort(signal);
          if(!(next instanceof PipeError) || !disconnected.has(next.status)) throw next;
        } finally{fresh.close();}
      }
      return failure;
    } finally {this.legacyWaits.delete(ctl);client.close();}
  }
}
