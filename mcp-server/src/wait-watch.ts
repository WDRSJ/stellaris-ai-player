// Query-only conditions for a single, scoped journal reader. Never produce
// an order, change the game clock, or manufacture a journal cursor here.
import {z} from "zod";
import {PipeError} from "./pipe-client.js";
import type {Response} from "./protocol.js";

type Row=Record<string,unknown>;
const record=(x:unknown):x is Row=>!!x&&typeof x==="object"&&!Array.isArray(x);
const id=z.string().min(1).max(96);
const domain=z.enum(["research","resources","construction","orders","planets","leaders",
  "traditions","fleets","war","exploration","diplomacy","events","intel","control","connection","government"]);
const predicate=z.object({resource_key:z.string().min(1).max(256).optional(),field:id,
  op:z.enum(["lt","lte","eq","gte","gt","changed"]),value:z.union([z.number().finite(),z.boolean()]).optional()
}).strict().superRefine(({op,value},ctx)=>{
  if(op==="changed"?value!==undefined:value===undefined||(op!=="eq"&&typeof value!=="number"))
    ctx.addIssue({code:"custom",path:["value"],message:"Omit value for changed. Use a number for comparisons or a boolean for eq."});
});
export const waitWatch=z.object({
  domains:z.array(domain).max(domain.options.length).optional(),
  events:z.array(id).max(12).optional(),
  objects:z.array(z.object({field:id,value:z.union([z.number().int().nonnegative().safe(),z.string().min(1).max(256)])}).strict()).max(8).optional(),
  thresholds:z.array(predicate).max(8).optional(),
  rearm:z.boolean().optional()
}).strict();
export type WatchInput=z.infer<typeof waitWatch>;
type Rule=NonNullable<WatchInput["thresholds"]>[number];
type Domain=z.infer<typeof domain>;
type Miss={group:string;index:number;reason:string};
type Read=(offset:number,limit:number)=>Promise<Response>;

// Source names are the notification lanes shared by both journals. A
// subscription matches an observed edge, never the absence of a row.
const sources:Record<Domain,RegExp>={
  research:/^research_(queues|slot|completed|control|started|action|cancel|preference|readback|replaced|replacement|hold)/u,
  resources:/^(resource_|severe_resource_|monthly_market_|market_)/u,
  construction:/^(construction_|queue_|starbase_|planet_decision_|terraforming_|megastructure_|outpost_station_)/u,
  orders:/^(operation_|queue_)/u,
  planets:/^(planet_|colony_|colonization_|population_|species_|terraforming_)/u,
  leaders:/^(leader_|council_)/u,
  traditions:/^(research_traditions|tradition_)/u,
  fleets:/^(owned_fleets|detected_fleets|fleet_|ship_|army_|hostile_|reinforcement_|military_action_|design_commit_|colony_ship_|navigation_)/u,
  war:/^(war_|ground_battles|peace_|system_under_attack|reported_system_threats|fauna_bombardment)/u,
  exploration:/^(survey_|outpost_|excavation_|archaeological_|astral_rift_|special_|waystation_|first_contact_|anomaly_|collect_data_|navigation_)/u,
  diplomacy:/^(diplomatic_|incoming_offers|war_invitations|galactic_community|current_federation|first_contact_|peace_)/u,
  events:/^(event_|country_events|receiver_messages|country_situations|managed_event_|pending_event|situation_log|native_(?:ai_)?event_|country_cycles|shroud_access|discovery_actions)/u,
  intel:/^(owned_spy_networks|rival_intel|war_warnings|detected_fleets|intel_)/u,
  control:/^(control_|release_|authority_|game_|economic_control_|research_control_|fleet_control_)/u,
  connection:/^(connection_|reacquired_|boundary_|session_changed)/u,
  government:/^(installed_civics|country_ideology|owned_relics|country_cycles|council_positions|country_situations)/u
};
// The compact item is produced once by notification_window.inc::Compact and
// shared by both the SP tracker and P0 Round::notify. Preserve the same keys
// when projecting a subscribed occurrence, including MOD definition names.
export const attentionAttributes=[
  "event_definition","situation_key","approach_key","waiting_for_vote","peace_status","available_trait_selections",
  "candidate_count","mia_type","return_date","our_side","locked","blocked","imminent","astral_rift_id","storm_id",
  "military_intel_level","timing","tenet_slot","tenet_index","contest_count","decline_state","requires_system",
  "free_trait_points","free_trait_picks","selection_group","missing_in_action","approach_id","combat_side",
  "owned_armies_observed","tradition_key","open_slots","position_key","points_remaining","contact_status_raw",
  "monthly_trade_count","native_archived","site_chapter_index","chapter_index","active_operation_count",
  "native_alert_key","cycle","modifier_key","occupation_months"
];
export const singleEvents=[
  "collect_data_progress","collect_data_order_ended","anomaly_research_progress","anomaly_research_ended",
  "navigation_progress","navigation_order_ended","excavation_completed","excavation_unconfirmed",
  "special_expansion_accepted","special_expansion_executing","special_expansion_interrupted",
  "outpost_station_completed","outpost_station_executing","outpost_station_interrupted","outpost_interrupted",
  "survey_interrupted","colonization_interrupted","fleet_move_interrupted","fleet_order_cancelled",
  "fleet_order_outcome_unknown","fleet_lifecycle_blocked","ship_queued","ship_interrupted","ship_outcome_unknown",
  "colony_ship_queued","colony_ship_interrupted","colony_ship_outcome_unknown",
  "army_batch_embarked","army_recruit_queued","army_recruit_unconfirmed","army_readback_incomplete","army_embarked",
  "army_landed","army_planet_ownership_changed","army_planet_control_changed","army_landing_order_changed",
  "army_location_changed","army_action_embark_all_progress","army_action_embark_all_completed","army_action_embark_all_outcome_unknown",
  "starbase_construction_executing","starbase_construction_completed","starbase_construction_outcome_unknown",
  "starbase_platform_upgrade_completed","starbase_platform_upgrade_executing","starbase_platform_upgrade_outcome_unknown",
  "design_commit_completed","design_commit_failed","design_commit_outcome_unknown",
  "peace_outcome_unknown","event_preselection_deferred","event_preselection_released","event_choice_unconfirmed",
  "native_event_decision","native_ai_event_processed","planet_decision_progress","planet_decision_unconfirmed",
  "megastructure_upgrade_completed","megastructure_upgrade_interrupted","megastructure_upgrade_executing",
  "megastructure_upgrade_outcome_unknown","megastructure_dismantle_completed","megastructure_dismantle_cancelled",
  "megastructure_dismantle_executing","megastructure_dismantle_outcome_unknown","military_action_cancelled",
  ...["army_action","military_action"].flatMap(name=>["accepted","executing","completed","failed","outcome_unknown"]
    .map(phase=>name+"_"+phase))
];
const sharedEvents=new Set(["attention_opened","attention_changed","attention_closed","attention_source_changed",
  "construction_completed","planet_decision_completed","queue_item_cancelled","reinforcement_items_cancelled",
  "diplomatic_proposal_resolution","terraforming_completed","terraforming_interrupted","terraforming_cancelled",
  "special_project_completed","special_project_failed","special_project_outcome_unknown","species_project_completed",
  "species_project_failed","species_project_outcome_unknown","terraforming_outcome_unknown",
  "species_project_executing","special_project_executing"]);
const pairedEvents=new Set(["authority_lost","boundary_missed","connection_paused","connection_requalified",
  "control_confirmed","control_released","control_requested","operation_result","operation_received",
  "reacquired_without_tail","release_requested","release_tail_confirmed","research_cancel_confirmed","simulation_day",
  "species_project_accepted"]);
const objectField=/^(?:[a-z_]+_(?:id|key)|area|research_area|source|kind|type|event_reference|event_definition|message_type|event_token|build_token|action|subject_kind)$/u;
const stock=new Set(["stockpile","stockpile_max","stockpile_remaining","stockpile_ratio","monthly_income","monthly_expense","monthly_net","capped","storage_limited"]);
const empire=new Set(["population","empire_size","owned_colony_count","naval_capacity_used",
  "naval_capacity.used","naval_capacity.capacity","naval_capacity.remaining","naval_capacity.over_capacity",
  "starbase_capacity.used","starbase_capacity.capacity","starbase_capacity.remaining"]);
const clock=new Set(["game_speed","is_paused","at_war"]);
const binary=new Set(["capped","storage_limited","naval_capacity.over_capacity","is_paused","at_war"]);
type Scalar=number|boolean;
const numeric=(x:unknown):x is number=>typeof x==="number"&&Number.isFinite(x);
function compare(v:Scalar,r:Rule) {
  if(r.op==="eq")return v===r.value;
  if(!numeric(v)||!numeric(r.value))return false;
  return r.op==="gte"?v>=r.value:r.op==="lte"?v<=r.value:r.op==="gt"?v>r.value:v<r.value;
}
function reading(source:Row|undefined,field:string):unknown {
  if(!source)return;
  if(field==="stockpile_ratio"||field==="stockpile_remaining"){
    const {stockpile,stockpile_max}=source;
    if(!numeric(stockpile)||!numeric(stockpile_max))return;
    return field==="stockpile_remaining"?stockpile_max-stockpile:stockpile_max>0?stockpile/stockpile_max:undefined;
  }
  const [name,part]=field.split(".",2),v=source[name];
  if(!part)return v;
  if(!record(v))return;
  if(part==="remaining"){
    if(numeric(v.remaining_raw)&&numeric(v.raw_scale)&&v.raw_scale>0)return v.remaining_raw/v.raw_scale;
    return numeric(v.capacity)&&numeric(v.used)?v.capacity-v.used:undefined;
  }
  return v[part];
}
const key=(r:Rule)=>JSON.stringify([r.resource_key,r.field,r.op,r.value]);
type WarSample={cursor:number;game_date:string|null;value:boolean};
export class WatchMemory {
  readonly values=new Map<string,Scalar>();
  readonly positions=new Map<string,number>();
  war?:WarSample;
}

// The token authenticates a stream position only. Carry observation options
// beside it so a caller can copy next_wait, or intentionally omit them by
// passing just the token. A one-shot rearm never propagates to the next call.
export function continueObservation<T extends {status:string;data:Row}>(reply:T,
  input:{until_game_date?:string;watch?:WatchInput}):T{
  const d=reply.data;
  if(reply.status!=="ok"||!record(d.next_wait)||d.stop_requested||d.requires_confirmation||d.resync_required)return reply;
  const dl=record(d.deadline)?d.deadline:undefined;
  const until=dl?.met===true?undefined:(dl?.until_game_date??input.until_game_date);
  const {rearm,...watch}=input.watch??{};
  if(!until&&!input.watch)return reply;
  return {...reply,data:{...d,next_wait:{...d.next_wait,
    ...(typeof until==="string"?{until_game_date:until}:{}),
    ...(input.watch&&d.wake_reason!=="watch_unavailable"?{watch}:{})}}};
}

export class WaitWatch {
  private readonly unavailable:Miss[]=[];
  private readonly matches:Row[]=[];
  private readonly rules:Map<number,Rule>=new Map();
  private readonly values=new Map<string,Scalar>();
  private readonly positions=new Map<string,number>();
  private readonly names=new Set<string>();
  private readonly objects=new Set<number>();
  private sampleKey?:string;
  private sampled?:string|null;
  private samples=0;
  private readonly last=new Map<number,Row>();
  private clockReads=0;
  private warReads=0;
  private war?:WarSample;
  private clockDate?:string|null;
  private lastClock?:string;
  private readonly paired:boolean;
  constructor(private readonly input:WatchInput,private readonly prior:WatchMemory,
    single?:{events:ReadonlySet<string>;fields:ReadonlySet<string>}) {
    this.paired=!single;
    const miss=(group:string,index:number,reason:string)=>this.unavailable.push({group,index,reason});
    input.events?.forEach((e,i)=>{
      if(sharedEvents.has(e)||(single?single.events.has(e):pairedEvents.has(e)))this.names.add(e);
      else miss("events",i,"not_in_journal_catalog");
    });
    input.objects?.forEach(({field},i)=>{
      if(objectField.test(field)&&field!=="session_id"&&field!=="player_id"&&
         (single?single.fields.has(field):pairedFields.has(field)))this.objects.add(i);
      else miss("objects",i,"not_in_journal_catalog");
    });
    input.thresholds?.forEach((r,i)=>{
      if(!(r.resource_key?stock.has(r.field):empire.has(r.field)||clock.has(r.field)))
        return miss("thresholds",i,"unsupported_field_or_resource");
      if(r.op!=="changed"&&binary.has(r.field)!==(typeof r.value==="boolean"))
        return miss("thresholds",i,"field_value_type_mismatch");
      this.rules.set(i,r);
      const k=key(r),previous=prior.values.get(k);
      if(!input.rearm&&previous!==undefined)this.values.set(k,previous);
      const offset=r.resource_key?prior.positions.get(r.resource_key):undefined;
      if(r.resource_key&&offset!==undefined)this.positions.set(r.resource_key,offset);
    });
  }
  get thresholds(){return this.rules.size>0;}
  get needsEconomy(){return [...this.rules.values()].some(r=>!clock.has(r.field));}
  get needsWar(){return this.paired&&[...this.rules.values()].some(r=>r.field==="at_war");}
  get pairedWar(){return this.war;}
  get observesEdges(){return !!(this.names.size||this.objects.size||this.input.domains?.length);}
  get triggered(){return this.matches.length>0;}
  get unavailableOnly(){return !this.thresholds&&!this.observesEdges;}
  // Called on raw, scoped rows and on compacted rows (which keep the original
  // notification source under attention_source).
  matchesEvent=(e:Row)=>{
    const name=String(e.event),source=e.attention_source??(name.startsWith("attention_")?e.source:undefined);
    if(this.names.has(name))return true;
    for(const d of this.input.domains??[]){
      if((d==="orders"&&(e.order_id!=null||e.operation_id!=null))||
          sources[d].test(name)||(typeof source==="string"&&sources[d].test(source)))return true;
    }
    for(const i of this.objects){
      const obj=this.input.objects![i];
      if((obj.field==="source"?source:e[obj.field])===obj.value)return true;
    }
    return false;
  };
  private observe(index:number,t:Rule,source:Row|undefined,reason?:string){
    const value=reading(source,t.field),k=key(t),previous=this.values.get(k);
    if(!(binary.has(t.field)?typeof value==="boolean":numeric(value))){
      this.rules.delete(index);this.last.delete(index);
      this.unavailable.push({group:"thresholds",index,reason:reason??"value_unavailable"});
      return;
    }
    const current=value as Scalar;
    const changed=t.op==="changed",met=changed?previous!==undefined&&current!==previous:compare(current,t);
    const baseline=changed&&previous===undefined;
    this.last.set(index,{index,value,met,...(baseline?{baseline:true}:{})});
    if(met&&(changed||previous===undefined||!compare(previous,t)))
      this.matches.push({threshold:index,value,...(changed?{previous}:{})});
    this.values.set(k,current);
  }
  // These fields are already in the scoped journal response, including
  // pages with important events. Never issue another IPC request for them.
  observeClock(r:Response){
    const rules=[...this.rules].filter(([,t])=>clock.has(t.field)&&!(this.paired&&t.field==="at_war"));
    if(!rules.length||this.triggered)return;
    const state=JSON.stringify(rules.map(([,t])=>r.data[t.field]));
    if(this.lastClock===state)return;
    this.lastClock=state;this.clockReads++;this.clockDate=r.game_date;
    for(const [i,t] of rules)this.observe(i,t,r.data);
  }
  // The paired event page belongs to Host, so its local military state is
  // not a reading of C. Use C's scoped war observer on first arm, then on
  // simulation pulses or relevant edges. A repeated prefix is not progress.
  async samplePairedWar(r:Response,events:unknown[],read:()=>Promise<Response>){
    if(!this.needsWar||this.triggered)return;
    const cursor=r.data.continue_from_cursor;
    if(typeof cursor!=="number"||!Number.isSafeInteger(cursor)||cursor<0)return;
    const prior=this.war??(this.input.rearm?undefined:this.prior.war);
    const fresh=prior&&events.some(e=>record(e)&&typeof e.event_cursor==="number"&&e.event_cursor>prior.cursor&&(
      e.event==="simulation_day"||e.event==="connection_requalified"||e.war_id!=null||
      e.source==="war_invitations"||e.source==="war_participation"||e.source==="war_warnings"||e.event==="diplomatic_proposal_resolution"));
    let reason:string|undefined;
    if(prior&&!fresh&&prior.cursor<=cursor){
      if(this.war===prior)return;
      this.war=prior;
    }else{
      const q=await read();
      this.warReads++;
      if(q.status==="ok"&&q.data.wars_available===true&&typeof q.data.at_war==="boolean")
        this.war={cursor,game_date:q.game_date,value:q.data.at_war};
      else{
        this.war=undefined;
        reason=q.status==="ok"?"wars_unavailable":q.status;
      }
    }
    const source=this.war?{at_war:this.war.value}:undefined;
    for(const [index,t] of this.rules)if(t.field==="at_war")this.observe(index,t,source,reason);
  }
  // Read at most once per observed game date/revision. The first read locates
  // MOD keys via the native resource catalogue. Later reads ask only for the
  // matching span, and check the key again before using an offset.
  async sample(r:Response,read:Read) {
    if(!this.needsEconomy||this.triggered)return;
    const stamp=JSON.stringify([r.game_date,r.data.state_revision??r.revision,r.data.event_cursor??r.data.continue_from_cursor]);
    if(this.sampleKey===stamp)return;
    this.sampleKey=stamp;
    const wanted=new Set<string>();
    for(const rule of this.rules.values())if(rule.resource_key)wanted.add(rule.resource_key);
    const known=[...wanted].map(k=>this.positions.get(k)).filter((x):x is number=>x!==undefined).sort((a,b)=>a-b);
    // A sparse MOD catalogue may put two watched keys hundreds of rows
    // apart. Never fetch the intervening pages once their positions are known.
    const spans:{offset:number;limit:number}[]=[];
    if(known.length===wanted.size)for(const pos of known){
      const last=spans.at(-1);
      if(last&&pos-last.offset<100)last.limit=pos-last.offset+1;
      else spans.push({offset:pos,limit:1});
    }
    let direct=spans.length>0;
    let {offset,limit}=spans.shift()??{offset:0,limit:wanted.size?100:1};
    const found=new Map<string,Row>();
    let headline:Row|undefined,reason:string|undefined,observed:string|null=null;
    for(let page=0;page<8;page++){
      const q=await read(offset,limit);
      if(q.status!=="ok"){
        if(["session_changed","not_bound","game_not_loaded","multiplayer_unsupported"].includes(q.status))
          throw new PipeError(q.status,"Observation scope changed while reading resource conditions.");
        reason=q.status;break;
      }
      if(headline&&observed!==q.game_date){reason="sample_date_changed";found.clear();headline=undefined;break;}
      headline??=q.data;observed=q.game_date;
      if(!wanted.size)break;
      const d=q.data,meta=record(d.page)?d.page:d;
      if(!Array.isArray(d.resources)||meta.offset!==offset){
        reason="resource_page_incomplete";break;
      }
      if(d.resource_rows_complete===false)reason="resource_page_incomplete";
      for(const [j,item] of d.resources.entries()){
        if(record(item)&&typeof item.resource_key==="string"&&wanted.has(item.resource_key)){
          found.set(item.resource_key,item);
          if(d.resource_rows_complete!==false)this.positions.set(item.resource_key,offset+j);
        }
      }
      if(direct&&found.size!==wanted.size&&spans.length){
        ({offset,limit}=spans.shift()!);
        continue;
      }
      if(direct&&found.size!==wanted.size){
        direct=false;this.positions.clear();found.clear();
        reason=page===7?"resource_page_incomplete":undefined;
        offset=0;limit=100;continue;
      }
      if(found.size===wanted.size||meta.next_offset==null)break;
      if(!Number.isSafeInteger(meta.next_offset)||Number(meta.next_offset)<=offset||page===7){
        reason="resource_page_incomplete";break;
      }
      offset=Number(meta.next_offset);
    }
    this.samples++;this.sampled=observed;
    for(const [index,t] of this.rules){
      if(clock.has(t.field))continue;
      this.observe(index,t,t.resource_key?found.get(t.resource_key):headline,reason);
    }
  }
  // Commit the latches only when a real result is returned. In particular an
  // interrupted resource probe cannot consume a crossing or advance an ACK.
  result(rows:unknown[],from:number,matched?:number[],commit=true) {
    if(commit){
      this.prior.values.clear();this.prior.positions.clear();
      this.prior.war=this.war;
      for(const [name,value] of this.values)this.prior.values.set(name,value);
      for(const [name,value] of this.positions)this.prior.positions.set(name,value);
    }
    const events=matched??rows.filter((e):e is Row=>record(e)&&this.matchesEvent(e))
      .flatMap(e=>Array.isArray(e.event_cursors)?e.event_cursors:[e.event_cursor]);
    const unavailable=[...this.unavailable];
    for(const index of this.rules.keys())if(!this.last.has(index))
      unavailable.push({group:"thresholds",index,reason:"not_sampled"});
    return {source:this.paired?"p0_journal":"journal",from_cursor:from,
      accepted:{events:this.names.size,objects:this.objects.size,domains:this.input.domains?.length??0,
        thresholds:this.last.size},unavailable,
      matches:[...this.matches,...(events.length?[{event_cursors:events}]:[])],
      ...(this.samples||this.clockReads||this.war||this.warReads?{sampling:{
        method:this.samples?"get_economy":this.clockReads?"journal":"get_wars",samples:this.samples||this.clockReads||this.warReads,
        game_date:this.samples?this.sampled:this.clockReads?this.clockDate:this.war?.game_date,
        ...(this.samples&&this.clockReads?{clock_samples:this.clockReads,clock_game_date:this.clockDate}:{}),
        ...(this.war?{war_sample:{method:"get_wars",observed_through:this.war.cursor,game_date:this.war.game_date,
          reads:this.warReads,reused:!this.warReads}}:{}),
        values:[...this.last.values()]}}:{})};
  }
}

const pairedFields=new Set([...attentionAttributes,...("operation_id country_id area planet_id queue_id queue_item_id colony_id carrier_id "+
  "proposal_id war_invitation voter_id recipient_id federation_id war_id deal_id subject_country_id overlord_country_id project_id resource_key "+
  "fleet_id leader_id target_country_id system_id event_instance_id source type kind event_reference attention_id "+
  "subject_id subject_fleet_id actor_id notification_id research_area event_token chain_key event_chain_id "+
  "counter_key mission_key mission_id point_key point_of_interest_id tech_key project_key situation_id resolution_id "+
  "first_contact_id ground_combat_id action_key position_id faction_id network_id spy_operation_id operation_event_id "+
  "megastructure_id agenda_key civic_key relic_key ideology_id species_id pop_group_id event_definition_id "+
  "message_type subject_kind army_id site_id astral_rift_id vivarium_critter_id followup_action_key followup_proposal_id action source_species_id "+
  "new_species_id uplifter_country_id cancel_operation_id template_id paid_design_id decision_key construction_key "+
  "deposit_id zone_slot_id zone_id district_id new_building_id").split(" ")]);
