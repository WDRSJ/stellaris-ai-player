// Deterministic external game frames. The entire client/server path on
// this side of the named pipe is production code. No game or model claimed.
import assert from "node:assert/strict";
export const scope={session_id:"sp-100-1234-1",player_id:"observer-sp-100-1234-1-0-1"};
export const hold={...scope,mode:"full_control",scope:"full_strategy",country_id:0,confirm:true,operation_id:"hold"};
export const district={...scope,planet_id:0,construction_type:"district",construction_key:"district_farming",commit:true,operation_id:"district-1"};
export function world(context){
  const {build}=context;
  const state={bound:false,active:false,alive:true,date:"2200.01.01",revision:5,cursor:4,country:0,
    orders:new Map(),writes:[],stock:2000,slots:7,queue:[],events:[],grant:1};
  const fingerprint=()=>({country_id:state.country,bound:true,empire_name:"恒星联盟",name_key:"empire_key",
    starting_system:3,founder_species:{species_id:17},session_id:scope.session_id,session_generation:"1",persistent_save_id:null});
  const strategy=()=>({country_id:state.country,active:state.active,new_orders_allowed_by_strategy:state.active,
    generation:1,solo_control_version:state.grant,scope:"full_strategy",owner:state.active?"singleplayer":"native",fault:null});
  const controls=()=>({managed_actions:[],bound:true,native_ai_suppressed:state.active,object_overrides:false,
    active_fleet_count:0,fleet_assignments:[],research_hold:false,construction_hold:false,expansion_hold:false,
    exploration_hold:false,colonization_hold:false,colonizer_build_hold:false,mode:state.active?"full_control":"native",
    full_strategy:strategy()});
  const reply=(data={},status="ok")=>({session_id:scope.session_id,player_id:state.bound?scope.player_id:null,
    country_id:state.bound?state.country:null,revision:state.revision,status,game_date:state.date,
    data:{session_generation:"1",build_id:build,game_clock_available:true,is_paused:!!state.paused,...data}});
  // Operations::list traverses newest to oldest for handback readback.
  const rows=()=>[...state.orders.values()].reverse();
  function boundary(req,socket){
    const {method,parameters:p,operation_id:id}=req;
    const early=state.before?.(req,socket,reply);
    if(early!==undefined)return early===false?undefined:early;
    if(!state.alive)return reply({},"no_game");
    if(method==="get_session")return reply({mode:"singleplayer",is_multiplayer:false,is_human_controlled:false,
      writes_allowed:true,writer_resumed:true,event_cursor:state.cursor,operations:rows(),
      ...(state.bound?{control_readback:controls(),civilization_fingerprint:fingerprint()}:{}),...state.session});
    if(method==="list_empires")return reply({available:true,offset:p.offset??0,next_offset:null,empires:[
      {country_id:0,controller_type:"ai",name:"恒星联盟",country_type:"default",can_observe:true,exists:true,is_human_controlled:false,human_controller_count:0},
      {country_id:1,controller_type:"human",name:"A",country_type:"default",can_observe:false,exists:true,is_human_controlled:true,human_controller_count:1}]});
    if(method==="observe_empire"){
      if(p.country_id!==0)return reply({},"permission_denied");
      state.bound=true;return reply({bound:true,event_cursor:state.cursor,writes_allowed:true,civilization_fingerprint:fingerprint()});
    }
    if(!state.bound||req.session_id!==scope.session_id||req.player_id!==scope.player_id)return reply({},"session_changed");
    if(method==="get_identity")return reply({bound:true,empire_name:"恒星联盟"});
    if(method==="get_control_state")return reply({...controls(),operations:rows().filter(o=>!p.operation_id||o.operation_id===p.operation_id),
      more_operations:false,operation_count:rows().length,...state.control});
    if(method==="get_research_control_state")return reply({areas:Object.fromEntries(["physics","engineering","society"].map(a=>[a,{control_mode:"native"}]))});
    if(method==="get_construction_control_state")return reply({mode:"native",colonies_readable:true,planets:[]});
    if(method==="get_research")return reply({areas:state.areas??{physics:{candidates:[],page:{next_offset:null}},engineering:{candidates:[],page:{next_offset:null}}}});
    if(method==="get_planet_build_options")return reply({planet_id:p.planet_id,options:[],queue:state.queue});
    if(method==="get_star_systems")return reply({systems:[state.system],offset:0,total_count:1,next_offset:null});
    if(method==="get_status")return reply(state.status??{});
    if(method==="get_wars")return reply({wars:[]});
    if(method==="get_pending_events")return reply({events:[]});
    if(method==="get_colonies"||method==="get_planets")return reply({planets:[]});
    if(method==="get_economy")return reply({resources:[]});
    if(method==="get_fleets")return reply({fleets:[]});
    if(method==="wait_for_update"||method==="get_changes"){
      const events=state.events.filter(e=>e.event_cursor>(p.event_cursor??0));
      return reply({level:"L0",mode:"singleplayer",is_multiplayer:false,is_human_controlled:false,
        event_cursor:state.cursor,writes_allowed:true,wake_reason:events.length?"event":"timeout",game_days_advanced:0,
        wait_budget_ms:p.timeout_ms??1000,events,has_more_events:false,continue_from_cursor:state.cursor,observed_event_cursor:state.cursor});
    }
    if(method==="clear_observation"){
      assert(!state.active);state.bound=false;return reply({bound:false});
    }
    if(method==="set_empire_control_mode"){
      assert(id);state.active=p.mode==="full_control";
      state.orders.set(id,{operation_id:id,method,mode:p.mode,operation_phase:"completed",operation_confirmed:true,readback_confirmed:true});
      return reply({operation_id:id,full_strategy:strategy(),readback_confirmed:true});
    }
    if(method==="queue_construction"){
      if(!state.active||!id)return reply({},"permission_denied");
      state.writes.push(id);
      if(state.orders.has(id))return reply(state.orders.get(id));
      if(state.stock<500)return reply({operation_id:id,reason:"insufficient_resources"},"command_rejected");
      state.stock-=500;
      const order={operation_id:id,method,operation_phase:"submitted",status:"queued",lifecycle_phase:"queued",
        planet_id:p.planet_id,queue_id:14,queue_item_id:state.orders.size+100,charge_confirmed:true,completion_confirmed:false};
      state.queue.push(order.queue_item_id);
      state.orders.set(id,order);
      if(state.loseAfter===id){socket.destroy();return;}
      return reply(order);
    }
    throw Error("Unhandled native boundary "+method);
  }
  context.game(boundary);
  return state;
}
export const session=c=>c.mode==="compact"?c.call("session",{op:"session",brief:true}):c.call("get_session",{brief:true});
export const control=(c,args={})=>c.mode==="compact"?c.call("control",{op:"state",...scope,...args}):c.call("get_control_state",{...scope,...args});
export async function take(c){
  const first=await session(c);
  assert.equal(first.session_id,scope.session_id,JSON.stringify(first).slice(0,450));
  const roster=await c.call("list_empires",{session_id:scope.session_id,limit:20});
  assert.equal(roster.data.empires[0].country_id,0);
  assert.equal(roster.data.empires[1].can_observe,false);
  const result=await c.call("observe_empire",{session_id:scope.session_id,country_id:0});
  assert.equal(result.player_id,scope.player_id);
  const held=await c.call("set_empire_control_mode",hold);
  assert.equal(held.data.goal_next?.state,"held",JSON.stringify(held).slice(0,650));
  assert.equal(held.summary?.full_strategy_active??held.data.full_strategy.active,true);
}
export async function release(c){
  const stopped=await c.call("set_empire_control_mode",{...scope,mode:"native",operation_id:"release"});
  assert.equal(stopped.data.release_readback?.confirmed,true,JSON.stringify(stopped).slice(0,650));
  assert.equal(stopped.status,"ok",JSON.stringify(stopped).slice(0,500));
  const done=await c.call("clear_observation",{...scope,operation_id:"detach"});
  assert.equal(done.status,"ok",JSON.stringify(done).slice(0,500));
}
