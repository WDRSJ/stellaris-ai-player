import { groupedRoute } from "./model-layer.js";
import { READ_BUDGET } from "./response-page.js";

type Row=Record<string,unknown>;
const record=(v:unknown):v is Row=>v!==null&&typeof v==="object"&&!Array.isArray(v);
const id=(v:unknown):v is number=>typeof v==="number"&&Number.isInteger(v)&&v>=0&&v<0xffffffff;
const token=(v:unknown):v is string=>typeof v==="string"&&/^[1-9][0-9]{0,19}$/u.test(v);
const operation=(v:unknown):v is string=>typeof v==="string"&&/^[A-Za-z0-9_.-]{1,64}$/u.test(v);
const resource=(v:unknown):v is string=>typeof v==="string"&&/^[a-z][a-z0-9_]{0,48}$/u.test(v);
const scriptKey=(v:unknown):v is string=>typeof v==="string"&&v.length>0&&v.length<=4096&&
  !v.includes("\u0000")&&Buffer.byteLength(v)<=4096;

// The native reader resolves the recipient's exact owned subject. An ID
// from another domain (or a ship without its witnessed fleet) cannot supply
// an alternative route. These links never imply an order or a selection.
export function subjectTargets(e:Row){
  const links:{method:string;params:Row}[]=[];
  const add=(method:string,params:Row)=>links.push({method,params});
  if(!id(e.subject_id))return links;
  switch(e.subject_kind){
    case "situation":add("get_situations",{situation_id:e.subject_id});break;
    case "system":add("get_star_systems",{system_id:e.subject_id,detail:true});break;
    case "sector":add("get_galaxy",{sectors:true,sector_id:e.subject_id});break;
    case "species":add("get_species",{modification:true,species_id:e.subject_id});break;
    case "megastructure":add("get_special_expansion_options",{megastructure_id:e.subject_id});break;
    case "starbase":add("get_military_ship_build_options",{starbase_management:true,starbase_id:e.subject_id});break;
    case "planet":add("get_planets",{planet_id:e.subject_id});break;
    case "colony":
      add("get_colonies",{colony_id:e.subject_id});
      add("get_planets",{management:true,colony_id:e.subject_id});
      break;
    case "leader":add("get_leaders",{leader_id:e.subject_id});break;
    case "fleet":add("get_fleets",{fleet_id:e.subject_id,detail:true});break;
    case "ship":
      if(id(e.subject_fleet_id))add("get_fleets",{fleet_id:e.subject_fleet_id,composition:true,ship_roster:true});
      break;
    case "army":add("get_armies",{army_id:e.subject_id,detail:true});break;
  }
  return links;
}

export function attentionTargets(e:Row){
  const links:{method:string;params:Row}[]=[];
  const add=(method:string,params:Row={})=>links.push({method,params});
  const kind=e.kind==="notification"||e.kind==="alert"?{kind:e.kind}:{};
  const exact=typeof e.attention_id==="string"&&/^[A-Za-z0-9_-]{1,96}$/u.test(e.attention_id);
  const overview=e.event==="attention_source_changed";
  add("get_status",{attention:true,...kind,...(exact&&!overview?{attention_id:e.attention_id}:{})});
  if(overview)return links;
  if(id(e.event_instance_id)&&e.event_instance_id>0&&e.event!=="attention_closed"){
    if(e.event_reference!=="historical"&&e.pending_candidate!==false){
      if(token(e.event_token))add("get_event_details",{event_instance_id:e.event_instance_id,event_token:e.event_token});
      else add("get_pending_events",{event_instance_id:e.event_instance_id});
    }
    links.push(...subjectTargets(e));
  }
  if(token(e.proposal_id)&&(e.type==="war_invitation"||e.source==="war_invitations"||e.war_invitation===true))
    add("get_diplomacy",{diplomatic_view:"war_invitations",proposal_id:e.proposal_id});
  else if(token(e.proposal_id))add("get_diplomatic_offers",{proposal_id:e.proposal_id,...(id(e.actor_id)?{actor_id:e.actor_id}:{})});
  if(id(e.war_id))add("get_wars",{war_id:e.war_id});
  if(id(e.project_id))add("get_situations",{projects:true,project_id:e.project_id});
  if(scriptKey(e.chain_key)&&e.chain_key.length<=256)
    add("get_situations",{event_chains:true,chain_key:e.chain_key});
  else if(e.source==="situation_log")add("get_situations",{event_chains:true});
  if(id(e.site_id))add("get_situations",{archaeological_sites:true,site_id:e.site_id});
  if(id(e.astral_rift_id)&&e.event!=="attention_closed"&&e.review_method!=="get_star_systems")
    add("get_situations",{astral_rifts:true,astral_rift_id:e.astral_rift_id});
  if(id(e.situation_id))add("get_situations",{situation_id:e.situation_id});
  if(id(e.leader_id))add("get_leaders",{leader_id:e.leader_id,...(e.type==="leader_unassigned"?{assignments:true}:{})});
  if(id(e.fleet_id))add("get_fleets",{fleet_id:e.fleet_id,detail:true});
  if(id(e.army_id))add("get_armies",{army_id:e.army_id,detail:true});
  if(id(e.colony_id))add("get_colonies",{colony_id:e.colony_id});
  else if(id(e.planet_id))add("get_planets",{planet_id:e.planet_id});
  if(id(e.colony_id)&&(id(e.pop_group_id)||e.type==="necrophage_low_pops")){
    add("get_planets",{management:true,section:"population",colony_id:e.colony_id,
      ...(id(e.pop_group_id)?{pop_group_id:e.pop_group_id}:{})});
    add("get_planets",{management:true,section:"demographics",colony_id:e.colony_id,
      ...(id(e.species_id)?{species_id:e.species_id}:{})});
  }
  if(id(e.system_id))add("get_star_systems",{system_id:e.system_id,detail:true});
  if(id(e.megastructure_id))add("get_special_expansion_options",{megastructure_id:e.megastructure_id});
  if(id(e.federation_id))add("get_diplomacy",{diplomatic_view:"federation"});
  if(id(e.target_country_id))add("get_diplomacy",{target_country_id:e.target_country_id});
  if(e.type==="can_modify_species"&&id(e.species_id))
    add("get_species",{modification:true,species_id:e.species_id});
  if(id(e.first_contact_id))add("get_diplomacy",{first_contacts:true,first_contact_id:e.first_contact_id});
  if(id(e.network_id))add("get_diplomacy",{spy_networks:true,network_id:e.network_id,
    ...(id(e.spy_operation_id)?{spy_operation_id:e.spy_operation_id}:{})});
  if(id(e.resolution_id))add("get_diplomacy",{resolutions:true,resolution_id:e.resolution_id});
  else if(e.resolutions===true)add("get_diplomacy",{resolutions:true});
  if(e.type==="tradition_available")add("get_traditions");
  if(e.type==="ascension_slot")add("get_traditions",{tradition_kind:"ascension_perk"});
  if(e.type==="civic_points"||e.type==="inactive_civic")
    add("get_government",{civics:true,...(scriptKey(e.civic_key)&&e.civic_key.length<=256?{civic_key:e.civic_key}:{})});
  if(e.type==="council_vacancy"||e.type==="council_slot"||e.type==="election")
    add("get_government",id(e.position_id)?{position_id:e.position_id}:{});
  if(e.type==="council_agenda_available"||e.type==="council_agenda_ready")
    add("get_government",{agendas:true,...(scriptKey(e.agenda_key)&&e.agenda_key.length<=256?{agenda_key:e.agenda_key}:{})});
  if(e.type==="relic_available"&&scriptKey(e.relic_key))add("get_government",{relics:true,relic_key:e.relic_key});
  if(e.empire_choices==="shroud")add("get_government",{empire_choices:"shroud"});
  if((e.empire_choices==="ideology"||e.empire_choices==="tenets")&&id(e.ideology_id))
    add("get_government",{empire_choices:e.empire_choices,ideology_id:e.ideology_id});
  if((e.discoveries==="astral_actions"||e.discoveries==="artifact_actions")&&scriptKey(e.action_key))
    add("get_government",{discoveries:e.discoveries,action_key:e.action_key});
  if(e.type==="can_enter_shroud"||e.type==="formless_reward_available")add("get_pending_events");
  if(e.type==="monthly_trade_unaffordable")add("get_economy",{market:true,market_view:"monthly"});
  if(resource(e.resource_key))add("get_economy",{breakdown:true,resource_key:e.resource_key,period:"current"});
  if(scriptKey(e.tech_key))add("get_research",{research_view:"completed",tech_key:e.tech_key});
  if(e.area==="physics"||e.area==="society"||e.area==="engineering")add("get_research",{area:e.area});
  return links;
}

// Add read-only destinations to the already delivered page. They are not new
// journal entries, do not perform extra reads and never acknowledge an edge.
// Validation is fail-closed: every identifier is taken from the delivered
// event and checked before it becomes a detail-call argument. Links carry only
// binding scope plus that identifier, never wait_token, next_wait, a pair or a
// proposed write. Reading a detail tool does not call Continuity.wait/p0Wait,
// so only a later wait with the returned pair advances (acknowledges) delivery.
export function attentionLinks<T extends {status:string;data:Row;session_id?:string|null;player_id?:string|null;
    country_id?:number|null}>(reply:T, full:boolean, paired=false):T {
  if(reply.status!=="ok"||!reply.session_id||!reply.player_id||!Array.isArray(reply.data.events))return reply;
  const scope:Row={session_id:reply.session_id,player_id:reply.player_id};
  const links:Row[]=[];
  // Preserve both the original order and the independently actionable object.
  // Budget selection happens after deduplication, so a large MOD key cannot
  // hide smaller links from the rest of this page.
  const candidates:{priority:number;link:Row}[]=[];
  const seen=new Set<string>();
  for(const e of reply.data.events){
    if(!record(e)||!Number.isSafeInteger(e.event_cursor)||Number(e.event_cursor)<0)continue;
    // Never build a detail call for another consumer/session/player/empire.
    if(e.session_id!==undefined&&e.session_id!==null&&e.session_id!==reply.session_id)continue;
    if(e.player_id!==undefined&&e.player_id!==null&&e.player_id!==reply.player_id)continue;
    if(e.country_id!==undefined&&e.country_id!==null){
      if(!id(e.country_id))continue;
      if(id(reply.country_id)&&e.country_id!==reply.country_id)continue;
    }
    if(typeof e.event!=="string")continue;
    const country=id(reply.country_id)?reply.country_id:e.country_id;
    if(paired&&!id(country))continue;
    const add=(method:string,parameters:Row,priority=2)=>{
      const grouped=full?undefined:groupedRoute(method);
      const args:Row={...scope,...(paired?{p0:true,country_id:country}:{}),...(grouped?{op:grouped.op}:{}),...parameters};
      const tool=`ai_player_${grouped?.group.name??method}`;
      const key=`${tool}\u0000${JSON.stringify(args)}`;
      if(seen.has(key))return;
      seen.add(key);
      candidates.push({priority,link:{event_cursor:e.event_cursor,tool,arguments:args}});
    };
    if(e.event.startsWith("attention_")){
      for(const {method,params} of attentionTargets(e))add(method,params,method==="get_status"?1:2);
      continue;
    }
    if(operation(e.operation_id))add("get_control_state",{operation_id:e.operation_id},1);
    let method:string|undefined;
    let parameters:Row={};
    if(e.event==="managed_event_pending"||e.event==="pending_event"){
      if(id(e.event_instance_id)&&e.event_instance_id>0&&token(e.event_token)){
        method="get_event_details";
        parameters={event_instance_id:e.event_instance_id,event_token:e.event_token};
      }else method="get_pending_events";
    }else if((e.event==="event_dialog_completed"||e.refresh_event_token===true)&&id(e.event_instance_id)){
      if(token(e.next_event_token)){
        method="get_event_details";
        parameters={event_instance_id:e.event_instance_id,event_token:e.next_event_token};
      }else{
        method="get_pending_events";
        parameters={event_instance_id:e.event_instance_id};
      }
    }else if((e.event==="research_completed"||e.event==="research_slot_idle"||e.event==="research_cancelled")&&
             (e.area==="physics"||e.area==="society"||e.area==="engineering")){
      // Current cards are a new observation. Never infer eligibility from
      // the completed tech, and collapse same-area completion + idle edges.
      method="get_research";parameters={area:e.area,limit:3};
    }else if(e.event==="diplomatic_proposal"||e.event==="peace_offered"){
      method="get_diplomatic_offers";
      if(id(e.actor_id))parameters.actor_id=e.actor_id;
      if(token(e.proposal_id))parameters.proposal_id=e.proposal_id;
    }else if((e.event.startsWith("special_project_")||e.event.startsWith("species_project_")||e.event==="operation_result"||
        e.event.startsWith("collect_data_"))&&id(e.project_id)){
      method="get_situations";parameters={projects:true,project_id:e.project_id};
    }else if(e.event==="astral_rift_event"&&id(e.astral_rift_id)){
      method="get_situations";parameters={astral_rifts:true,astral_rift_id:e.astral_rift_id};
    }else if((e.event.startsWith("excavation_")||e.event.startsWith("archaeology_"))&&id(e.site_id)){
      method="get_situations";parameters={archaeological_sites:true,site_id:e.site_id};
    }else if((e.event==="war_declared"||e.event==="war_joined")&&id(e.war_id)){
      method="get_wars";parameters={war_id:e.war_id};
    }else if((e.event==="colony_roster_added"||e.event==="colony_roster_removed"||e.event==="colony_ownership_changed"||
        e.event==="colony_occupation_changed"||e.event==="colony_control_changed"||e.event==="colonization_started"||
        e.event==="colonization_completed")&&id(e.planet_id)){
      method="get_colonies";parameters={planet_id:e.planet_id};
    }else if((e.event==="fleet_reinforced"||e.event==="fleet_control_lost")&&id(e.fleet_id)){
      method="get_fleets";parameters={fleet_id:e.fleet_id,detail:true};
    }else if((e.event==="army_recruited"||e.event==="army_entered_combat"||e.event==="army_left_combat")&&id(e.army_id)){
      method="get_armies";parameters={army_id:e.army_id,detail:true};
    }else if(e.event==="construction_queue_idle"&&id(e.planet_id)){
      method="get_planet_build_options";parameters={planet_id:e.planet_id};
    }else if(e.event==="construction_completed"&&id(e.planet_id)&&scriptKey(e.construction_key)){
      method="get_planet_build_options";parameters={planet_id:e.planet_id,construction_key:e.construction_key,
        buildable_only:false,include_built:true};
    }else if((e.event==="hostile_detected"||e.event==="system_under_attack"||e.event==="fleet_engaged")&&id(e.system_id)){
      method="get_star_systems";parameters={system_id:e.system_id,detail:true};
    }else if((e.event==="resource_shortage"||e.event==="severe_resource_shortage")&&resource(e.resource_key)){
      method="get_economy";parameters={breakdown:true,resource_key:e.resource_key,period:"current"};
    }
    if(method)add(method,parameters,method==="get_event_details"||method==="get_pending_events"||
      method==="get_diplomatic_offers"?0:2);
    if(id(e.event_instance_id))for(const link of subjectTargets(e))add(link.method,link.params,3);
    if(id(e.project_id)&&scriptKey(e.chain_key)&&e.chain_key.length<=256)
      add("get_situations",{event_chains:true,chain_key:e.chain_key},3);
    if(e.event.startsWith("species_project_")&&id(e.species_id))
      add("get_species",{modification:true,species_id:e.species_id},3);
    if((e.event.startsWith("fleet_")||e.event.startsWith("ship_")||e.event.startsWith("reinforce")||
       e.event.startsWith("collect_data_")||e.event.startsWith("excavation_")||
       e.event.startsWith("direct_attack_"))&&id(e.fleet_id))add("get_fleets",{fleet_id:e.fleet_id,detail:true},3);
    if((e.event.startsWith("army_")||e.event.startsWith("embark")||e.event.startsWith("landing_"))&&id(e.army_id))
      add("get_armies",{army_id:e.army_id,detail:true},3);
  }
  // Give each cursor a first destination, then fill remaining slots from
  // alternate destinations. Stable sorting preserves journal order per tier.
  const covered=new Set<unknown>();
  const remaining:Row[]=[];
  const take=(link:Row)=>{
    if(links.length>=6)return;
    links.push(link);
    const enriched={...reply,data:{...reply.data,attention_links:links}};
    if(Buffer.byteLength(JSON.stringify(enriched))>READ_BUDGET-512){links.pop();return;}
    covered.add(link.event_cursor);
  };
  for(const {link} of candidates.sort((a,b)=>a.priority-b.priority)){
    if(covered.has(link.event_cursor))remaining.push(link);
    else take(link);
    if(links.length===6)break;
  }
  for(const link of remaining)take(link);
  return links.length?{...reply,data:{...reply.data,attention_links:links}}:reply;
}
