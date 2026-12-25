// Production MCP routes and on-disk continuity tested against a local fixture.
// No game, DSH, paired roles or model decisions are simulated as live evidence.
import assert from "node:assert/strict";
import {test} from "node:test";
import {join} from "node:path";
import {mkdirSync,mkdtempSync} from "node:fs";
import {registerTools,pausedContinuation} from "../dist/tools.js";
import {buildId} from "../dist/protocol.js";
import {LiteRuntime} from "../dist/lite.js";
import {Continuity} from "../dist/continuity.js";
import {bounded,frontMatter,briefRead,resultScope,READ_BUDGET} from "../dist/response-page.js";
test("brief survey preserves observed attribution without guessing missing evidence",()=>{
  for(const evidence of [
    {ship_contribution_confirmed:false,ship_seen_at_target:false,confirmed_scan_order_id:null},
    {ship_contribution_confirmed:true,ship_seen_at_target:true,confirmed_scan_order_id:0},
    {}
  ]){
    const order={operation_id:"survey-check",method:"order_survey",status:"completed",
      completion_basis:"country_system_surveyed",surveyed_planets:9,total_planets:9,...evidence};
    const compact=briefRead("get_control_state",{status:"ok",data:{operations:[order]}});
    assert.deepEqual(compact.data.operations[0],order);
  }
});
const parent=process.argv[2];
assert(parent,"Pass an isolated build directory for test checkpoints.");
mkdirSync(parent,{recursive:true});
const scope={session_id:"sp-100-1234-1",player_id:"observer-sp-100-1234-1-0-1"};
const signal=new AbortController().signal;
const common={country_id:0,exists:true,controller_type:"ai",is_human_controlled:false,human_controller_count:0,can_observe:true,country_type:"default",name:"格罗联邦"};
const controls={managed_actions:[],bound:true,native_ai_suppressed:false,object_overrides:false,active_fleet_count:0,fleet_assignments:[],
 research_hold:false,construction_hold:false,expansion_hold:false,exploration_hold:false,colonization_hold:false,colonizer_build_hold:false};
const session=(data={},status="ok")=>({...scope,country_id:0,revision:5,status,game_date:"2200.01.01",
 data:{session_generation:"1",build_id:buildId,game_clock_available:true,is_paused:false,...data}});
function harness(mode){
 const state={active:false,writes:[],dir:mkdtempSync(join(parent,"goal-")),duplicate:false};
 const strategy=()=>({country_id:0,active:state.active,new_orders_allowed_by_strategy:state.active,
   generation:1,owner:state.active?"dsh":"native",fault:null,...state.overrideStrategy});
 function connect(){
   const ledger=state.ledger=new Continuity(state.dir);
   const tools=new Map();
   const lite=state.lite=new LiteRuntime({toolMode:"full"}); // no idle watcher in tests
   const request=async(method,args)=>{
     (state.reads??=[]).push([method,args.parameters]);
     const reply=async()=>{
       if(method==="list_empires"){
         const {offset}=args.parameters;
         return session({available:true,offset,empires:offset===0?[common]:
           [{...common,name:state.duplicate?common.name:"乙国",country_id:25}],next_offset:offset===0?25:null});
       }
       if(method==="get_session")return {...session({mode:"singleplayer",writes_allowed:true,writer_resumed:true,
         is_multiplayer:false,is_human_controlled:false,event_cursor:4,operations:state.operations,
         control_readback:{...controls,mode:state.active?"full_control":"native",full_strategy:strategy(),...state.overrideControl},
         ...state.overrideSession}),...state.overrideScope};
       if(method==="get_control_state")return session({...controls,mode:state.active?"full_control":"native",full_strategy:strategy(),
         operations:[{operation_id:"pending-build",method:"queue_construction",operation_phase:"submitted"}],more_operations:true,operation_count:11,...state.currentRead});
       if(method==="get_research_control_state")return session({areas:Object.fromEntries(["physics","engineering","society"].map(a=>[a,{control_mode:"native"}]))});
       if(method==="get_construction_control_state")return session({mode:"native",colonies_readable:true,planets:[]});
       if(method==="get_identity")return session({bound:true,empire_name:common.name});
       if(method==="get_planet_build_options")return session({planet_id:args.parameters.planet_id,options:[]});
       if(method==="get_research")return session({areas:{physics:{candidates:[],page:{next_offset:null}},engineering:{candidates:[],page:{next_offset:null}}}});
       if(method==="get_military_ship_build_options")return session({ship_role:args.parameters.ship_role});
       if(method==="get_diplomacy")return session({reason:"not_granted"},"permission_denied");
       if(method==="get_status")return session({});
       throw Error("unexpected request "+method);
     };
     if(method===(state.delay??"queue_construction")&&state.before){state.before.resolve();await state.resume.promise;}
     args.beforeSend?.();
     if(args.changesState){
       state.writes.push([method,args.operationId,args.parameters]);
       if(method==="observe_empire"){
         const r=session({event_cursor:4,writes_allowed:true});
         ledger.accept(method,r);return r;
       }
       if(method==="set_empire_control_mode"){
         state.active=args.parameters.mode==="full_control";
         state.operations=[{operation_id:args.operationId,method,operation_phase:"completed",operation_confirmed:true,readback_confirmed:true}];
       }
       if(method==="clear_observation"){
         const r={...session({bound:false,...state.clearReply}),player_id:null,country_id:null};ledger.accept(method,r);return r;
       }
       return session({operation_id:args.operationId,full_strategy:strategy(),readback_confirmed:true,extra:"x".repeat(2100)});
     }
     const r=await reply();ledger.accept(method,r);return r;
   };
   registerTools({registerTool:(name,cfg,fn)=>tools.set(name,{cfg,fn})},{request,continuity:ledger},{toolMode:mode,logEnabled:false},lite);
   state.call=async(name,args={})=>{
     const {cfg,fn}=tools.get("ai_player_"+name);
     const r=await fn(cfg.inputSchema.parse(args),{signal});return r.structuredContent;
   };
 }
 state.restart=()=>{state.lite.close();connect();};
 connect();
 state.start=async()=>{
   const o=await state.call("observe_empire",{session_id:scope.session_id,country_id:0});
   assert.deepEqual(o.data.l0_pair,{since_revision:5,event_cursor:4});
   const hold=await state.call("set_empire_control_mode",{...scope,mode:"full_control",scope:"full_strategy",country_id:0,confirm:true,operation_id:"hold"});
   assert.equal(hold.data.goal_next.state,"held");
   assert.equal(hold.summary.full_strategy_active,true);
 };
 return state;
}
test("Desktop compressed head preserves complete binding and command identity",()=>{
 const session_id="sp-12345-123456789012345678-2",player_id="observer-"+session_id+"-16777221-1";
 const data={operation_id:"r1-bind-12345",mode:"native",full_strategy:{active:false},extra:"x".repeat(13000)};
 const row=frontMatter({protocol_version:1,request_id:"01234567-1234-5678-abcd-123456789012",game_date:"2281.07.01",
   status:"ok",session_id,player_id,country_id:16777221,data});
 const head=JSON.stringify(row).slice(0,260);
 for(const [k,v] of Object.entries({session_id,player_id,country_id:16777221,operation_id:data.operation_id,full_strategy_active:false})){
   assert.equal(row.summary[k],v);
   assert.ok(head.includes(JSON.stringify({[k]:v}).slice(1,-1)));
 }
 assert.equal(row.data,data);
});
test("Scope derives only from observed mode or actor. Separate strict charge and quote subset",()=>{
 assert.equal(resultScope({player_id:scope.player_id}),"singleplayer");
 assert.equal(resultScope({player_id:"p0-1"}),"multiplayer");
 assert.equal(resultScope({player_id:scope.player_id,data:{is_multiplayer:true}}),"unknown");
 assert.equal(resultScope({status:"ok"}),"unknown");
 const row={charge_matches_quote:false,quoted_amounts_match:true,unquoted_delta_raw:{energy:"200"}};
 const reply=briefRead("get_control_state",session({operations:[row]}));
 assert.deepEqual(reply.data.operations,[row]);
});
test("A quiet paused L0 suggests a fresh long wait without extending the actual budget",()=>{
 const src=session({level:"L0",is_paused:true,wake_reason:"timeout",events:[],wait_budget_ms:1000,
   game_days_advanced:0,continue_from_cursor:22,observed_event_cursor:29,has_more_events:false});
 const result=pausedContinuation(src);
 assert.deepEqual(result.data.next_wait,{...scope,level:"L0",since_revision:5,event_cursor:22,timeout_ms:45000});
 assert.equal(result.data.wait_budget_ms,1000);
 assert.equal(src.data.next_wait,undefined);
 for(const override of [{is_paused:false},{wake_reason:"game_resumed"},{events:[{event:"managed_event_pending"}]},
   {resync_required:true},{history_gap:true},{stop_requested:true},{has_more_events:true},{requires_confirmation:true}]){
   assert.equal(pausedContinuation({...src,data:{...src.data,...override}}).data.next_wait,undefined);
 }
});
test("The response budget preserves an intact L0 handoff and never confirms dropped events",()=>{
 const next_wait={wait_token:"l0.5.6.O_AFe4BQOe8pVRjgztDWbn",timeout_ms:45000};
 const page=session({level:"L0",events:[{event:"research_completed"}],next_wait,extra:"x".repeat(READ_BUDGET)});
 const compact=bounded(page);
 assert.deepEqual(compact.data.events,page.data.events);
 assert.deepEqual(compact.data.next_wait,next_wait);
 assert.match(JSON.stringify(frontMatter({...compact,data:{...compact.data,extra:"x".repeat(2100)}})).slice(0,260),/wait_token/u);
 const dropped=bounded(session({level:"L0",events:[{event:"fixture",extra:"x".repeat(READ_BUDGET)}],next_wait}));
 assert.equal(dropped.status,"resync_required");
 assert.equal(dropped.data.next_wait,undefined);
});
test("P0 tokens bind country 0, world, and the exact delivered pair",async()=>{
 const ledger=new Continuity(mkdtempSync(join(parent,"p0-token-")));
 const world={session_id:"mp-token",player_id:"p0-mp-token",country_id:0,world_id:"world-1"};
 const base={since_revision:582,event_cursor:127};
 const sent={since_revision:586,event_cursor:138};
 let polls=0;
 const read=()=>{
   polls++;
   return {status:"ok",...world,revision:sent.since_revision,data:{world_id:world.world_id,
     events:[{event:"command_completed"}],continue_from_cursor:sent.event_cursor,has_more_events:true}};
 };
 ledger.rememberP0(world,"hold","fixture",true);
 const start=ledger.p0Start(world,base,"hold");
 const requested=ledger.resolveWaitToken(start.wait_token);
 assert.deepEqual(requested,{...base,session_id:world.session_id,player_id:world.player_id,level:"L0",timeout_ms:45000});
 const delivery=await ledger.p0Wait(world,requested,async()=>read(),"hold");
 assert.equal(delivery.data.confirmation_advanced,false);
 const mixed=await ledger.p0Wait(world,{since_revision:sent.since_revision,event_cursor:base.event_cursor},async()=>read(),"hold");
 assert.equal(mixed.status,"resync_required");
 assert.equal(mixed.data.reason,"revision_cursor_pair_mismatch");
 assert.equal(mixed.data.confirmation_advanced,false);
 assert.deepEqual(mixed.data.resume_pair,base);
 const retry=await ledger.p0Wait(world,ledger.resolveWaitToken(mixed.data.next_wait.wait_token),async()=>read(),"hold");
 assert.equal(retry.data.response_retry,true);
 assert.deepEqual(retry.data.events,delivery.data.events);
 assert.equal(polls,1);
 const status=await ledger.p0Wait(world,ledger.resolveWaitToken(delivery.data.next_wait.wait_token),async()=>read(),"hold");
 assert.equal(status.data.confirmation_advanced,true);
 assert.equal(polls,2);
 ledger.rememberP0({...world,world_id:"world-2"},"hold-2","fixture",true);
 assert.equal(ledger.resolveWaitToken(delivery.data.next_wait.wait_token),undefined);
});
test("SP compact construction keeps unresolved and terminal receipts, including strict charges",()=>{
 const a={order_id:1,status:"queued",charge_matches_quote:false,quoted_amounts_match:true,unquoted_delta_raw:{physics:"100"}};
 const r=briefRead("get_construction_control_state",session({planets:[
   {planet_id:1,pending:[],unconfirmed_orders:[]},{planet_id:2,active_orders:[a]},
   {planet_id:3,terminal_orders:[a]},{planet_id:4,unconfirmed_orders:[a]}]}));
 assert.equal(r.data.idle_planets_omitted,1);
 assert.deepEqual(r.data.planets,[{planet_id:2,active_orders:[a]},{planet_id:3,terminal_orders:[a]},{planet_id:4,unconfirmed_orders:[a]}]);
});
test("SP research readback retains the old topic, new topic and independent bank, with a lossless full path",()=>{
 const rep={state:"replaced",from:"defense",to:"gene",cancellation_confirmed:true,selection_confirmed:true,
   points_readback_complete:true,points_preserved:true,other_areas_preserved:true,other_areas:[{detail:"x".repeat(2400)}],
   points_at_request:{progress_raw:144700297},points_before_cancel:{progress_raw:175159576,scale:100000},
   old_saved_after_cancel_raw:175159576,stored_before_raw:0,stored_after_cancel_raw:0,stored_raw:0,saved_before_raw:0,
   points_after_selection:{progress_raw:0,scale:100000}};
 const op={operation_id:"uwi-r1-research-0003",method:"set_research",operation_phase:"completed",last_readback:rep};
 for(const [method,raw,get] of [["get_control_state",session({operations:[op]}),x=>x.data.operations[0].last_readback],
   ["get_research_control_state",session({areas:{society:{last_replacement:rep}}}),x=>x.data.areas.society.last_replacement]]){
   const original=structuredClone(raw);
   const projected=briefRead(method,raw);
   const v=get(projected);
   assert.equal(v.points_before_cancel.progress_raw,v.old_saved_after_cancel_raw);
   assert.equal(v.old_saved_after_cancel_raw,175159576);
   assert.equal(v.points_after_selection.progress_raw,0);
   assert.equal(v.stored_raw,0);assert.equal(v.stored_after_cancel_raw,0);
   assert.equal(v.points_preserved,true);assert.equal(v.other_areas_preserved,true);
   assert.ok(Buffer.byteLength(JSON.stringify(projected))<1700);
   assert.ok(JSON.stringify(frontMatter(raw)).slice(0,260).includes('"old_saved_after_cancel_raw":175159576'));
   assert.deepEqual(raw,original);
   const failed=structuredClone(original);
   Object.assign(get(failed),{partial_execution:true,recovery_required:true,selection_confirmed:false});
   assert.deepEqual(get(briefRead(method,failed)),get(failed));
 }
});
test("Handback head distinguishes visible unresolved operations from a complete ledger",()=>{
 const r=session({release_readback:{confirmed:true,all_orders_visible:false,unresolved_operations:[{operation_id:"p1"}]},full_strategy:{active:false},extra:"x".repeat(3200)});
 const head=frontMatter(r).summary;
 assert.equal(head.release_confirmed,true);assert.equal(head.visible_unresolved,1);
 assert.equal(head.all_orders_visible,false);
});
test("A paid cancellation retains both IDs, strict refund verdict and native stage through L0 and briefs",async()=>{
  for(const verdict of [true,false,null]){
    const event={...scope,event:"construction_cancelled",event_cursor:5,country_id:0,game_date:"2281.11.23",
      operation_id:"s9-building",operation_phase:"cancelled",method:"queue_construction",order_id:2,
      status:"cancelled",submitted:true,cancellation_confirmed:true,completion_confirmed:false,do_not_retry:true,
      cancel_operation_id:"s9-cancel_queue",cancelled_order_id:2,queue_id:10,queue_item_id:1526726686,
      refund_matches_debit:verdict,refund_raw:verdict===null?null:{minerals:verdict?"36000000":"30000000"},
      refund_step:8214826,stockpile_delta_raw:{minerals:"36000000"},charge_matches_quote:true,
      execution_stage:"cancelled_after_submission",reason:"native_queue_removal_confirmed",extra:"x".repeat(2800)};
    const runtime=new LiteRuntime({toolMode:"full",requestTimeoutMs:5000},async()=>true,()=>({
      close(){},async request(){return {...session({event_cursor:5,events:[event]}),revision:6,game_date:"2281.11.23"};}
    }));
    try{
      runtime.observed(session({event_cursor:4}));
      const l0=await runtime.wait({...scope,level:"L0",since_revision:5,event_cursor:4,timeout_ms:1000},signal);
      const control=briefRead("get_control_state",session({operations:[event]}));
      const queue=briefRead("get_construction_control_state",session({planets:[{planet_id:74,terminal_orders:[event]}]}));
      for(const row of [l0.data.events[0],control.data.operations[0],queue.data.planets[0].terminal_orders[0]]){
        for(const k of ["operation_id","cancel_operation_id","cancelled_order_id","queue_item_id","refund_raw",
          "refund_matches_debit","refund_step","execution_stage","completion_confirmed","charge_matches_quote"])
          assert.deepEqual(row[k],event[k],k);
      }
      assert.equal(frontMatter(session({operations:[event]})).summary.refund_matches_debit,verdict);
      assert.equal(l0.data.continue_from_cursor,5);
    }finally{runtime.close();}
  }
});
test("A withdrawn unposted order does not invent a refund or native payment",()=>{
  const op={method:"queue_construction",operation_phase:"cancelled",execution_stage:"cancelled_before_submission",
    no_execution_confirmed:true,submitted:false};
  assert.deepEqual(briefRead("get_control_state",session({operations:[op]})).data.operations,[op]);
});
test("F round six: current order sample can supersede an earlier research report and label an event pause",()=>{
  const slots={engineering:"idle",physics:"idle",society:"researching"};
  const old=session({areas:{physics:{slot_state:"researching",current_tech_key:"old"}}});
  const current={...session({research_slots:slots,pause_source:"event_popup",is_paused:true,
    operations:[{operation_id:"farm",method:"queue_construction",order_id:4,queue_item_id:1694498832,
      operation_phase:"accepted",operation_confirmed:false,charge_matches_quote:true,cost_raw:{minerals:"18000000"}}]}),
    revision:556,game_date:"2283.01.02"};
  old.game_date="2282.11.26";
  assert.equal(briefRead("get_research_control_state",old).data.areas.physics.slot_state,"researching");
  const r=briefRead("get_control_state",current);
  assert.equal(r.data.pause_source,"event_popup");
  assert.equal(r.data.operations[0].order_id,4);
  assert.deepEqual(r.data.research_slots,slots);
  assert.equal(r.data.operations[0].operation_confirmed,false);
  const v=frontMatter({...r,data:{...r.data,extra:"x".repeat(2400)}});
  assert.deepEqual(v.summary.idle_research,["engineering","physics"]);
  assert.equal(v.summary.as_of,"2283.01.02");
  assert.equal(v.summary.pause_source,"event_popup");
  assert.ok(Object.keys(v).indexOf("summary")<Object.keys(v).indexOf("data"));
  const pending=frontMatter({...v,data:{...v.data,research_slots:{physics:"selection_pending",engineering:"unknown"}}});
  assert.equal(pending.summary?.idle_research,undefined);
});
test("Legacy foreground long wait aborts immediately on explicit stop",async()=>{
  const ready=Promise.withResolvers();
  const r=new LiteRuntime({toolMode:"full",requestTimeoutMs:5000},async()=>true,()=>({
    close(){},request(_name,{signal:s}){
      ready.resolve();
      return new Promise((_,reject)=>s.addEventListener("abort",()=>reject(s.reason),{once:true}));
    }}));
  try{
    const pending=r.wait({...scope,since_revision:5,event_cursor:4,timeout_ms:45000},signal);
    await ready.promise;
    r.stopListening();
    await assert.rejects(pending,e=>e.status==="cancelled"||e.name==="AbortError");
  }finally{r.close();}
});
test("Only a caller wait marks solo activity, including foreground catch-up after a passive listener",async()=>{
 const polls=[];
 const ready=Promise.withResolvers();
 const runtime=new LiteRuntime({toolMode:"compact",requestTimeoutMs:5000},async()=>true,()=>({
   close(){},
   async request(name,{parameters:p,signal:cancel}){
     assert.equal(name,"wait_for_update");
     polls.push(p);
     if(polls.length===2){
       ready.resolve();
       return new Promise((_,reject)=>cancel.addEventListener("abort",()=>reject(cancel.reason),{once:true}));
     }
     const cursor=pollCursor(p);
     return {...session({event_cursor:cursor,events:cursor===p.event_cursor?[]:
       [{...scope,country_id:0,event_cursor:cursor,event:"research_completed",area:"physics"}]}),revision:cursor+1};
   }
 }));
 function pollCursor(p){return p.poll_only?p.event_cursor:p.event_cursor+1;}
 const timer=setTimeout(()=>ready.reject(new Error("Passive listener did not start.")),5000);
 try {
   runtime.observed(session({event_cursor:4}));
   await ready.promise;
   const r=await runtime.wait({...scope,level:"L0",since_revision:5,event_cursor:4,timeout_ms:1000},signal);
   assert.equal(r.status,"ok");
   assert.equal(r.data.event_cursor,5);
   const next=await runtime.wait({...scope,level:"L0",since_revision:r.revision,event_cursor:5,timeout_ms:1000},signal);
   assert.equal(next.status,"ok");
   assert.equal(next.data.event_cursor,6);
   assert.deepEqual(polls.map(p=>[p.event_cursor,p.foreground_wait,p.poll_only]),
     [[4,undefined,undefined],[5,undefined,undefined],[5,true,true],[5,true,undefined]]);
 }finally{clearTimeout(timer);runtime.close();}
});
for(const mode of ["compact","full"]){
 test(mode+" brief identity, construction and mixed batch consume presentation flags before IPC",async()=>{
   const h=harness(mode);await h.start();
   const id=await h.call(mode==="compact"?"control":"get_identity",{...scope,brief:true,...(mode==="compact"?{op:"identity"}:{})});
   const queue=await h.call(mode==="compact"?"construction":"get_construction_control_state",{...scope,brief:true,...(mode==="compact"?{op:"state"}:{})});
   assert.equal(id.data.empire_name,common.name);assert.equal(id.data.brief,true);
   assert.equal(queue.data.brief,true);
   const q=await h.call("execute_batch",{...scope,brief:true,queries:[{method:"get_identity"},{method:"get_research",area:"physics"},
     {method:"get_planet_build_options",planet_id:0},{method:"get_construction_control_state"},{method:"get_control_state",operation_id:"hold"},
     {method:"get_research_control_state",brief:false}]});
   assert.equal(q.status,"ok");
   assert.equal(q.results.length,6);
   assert.deepEqual(Object.keys(q.results[1].reply.data.areas),["physics"]);
   assert.equal(q.results.at(-1).reply.data.brief,undefined);
   assert(!h.reads.some(([,args])=>args&&"brief" in args));
   assert(!h.reads.some(([name,args])=>name==="get_research"&&args&&"area" in args));
   assert.equal((await h.call("execute_batch",{...scope,queries:[{method:"get_identity",operation_id:"hold"}]})).status,"batch_stopped");
   assert.equal((await h.call("execute_batch",{...scope,queries:[{method:"get_planet_build_options"}]})).status,"batch_stopped");
 });
 test(mode+" redundant ordinary SP commit cannot upgrade an unspecified building",async()=>{
   const h=harness(mode);await h.start();
   const req={...scope,planet_id:0,construction_type:"district",construction_key:"farm",commit:true,operation_id:"d1"};
   assert.equal((await h.call("queue_construction",req)).status,"ok");
   assert.equal(h.writes.at(-1)[2].commit,undefined);
   assert.equal((await h.call("queue_construction",{...req,building_id:0})).status,"invalid_request");
 });
 test(mode+" redundant commit on P0 district and building reaches the same session check",async()=>{
   // Deliberately use the SP fixture. A well-formed P0 order reaches world
   // verification, but cannot execute in this session.
   const h=harness(mode);
   const req={session_id:"123-456-2",player_id:"p0-123-456-2",p0:true,country_id:3,
     planet_id:173,construction_type:"district",construction_key:"district_mining",operation_id:"mining-001",confirm:true};
   const call=args=>h.call("queue_construction",{...req,...args});
   for(const row of [{},{construction_type:"building",construction_key:"building_foundry_1",zone_id:0}]){
     assert.equal((await call(row)).status,"multiplayer_unsupported");
     assert.equal((await call({...row,commit:true})).status,"multiplayer_unsupported");
   }
   assert.equal((await call({commit:true,confirm:undefined})).data.reason,"p0_explicit_confirmation_and_id_required");
   assert.equal((await call({construction_type:"upgrade_building",building_id:0,zone_id:0})).data.reason,"upgrade_building_fields_mismatch");
   await assert.rejects(call({commit:false}),/true/);
   assert.equal(h.writes.length,0);
 });
 test(mode+" a blocker uses its deposit and never the building zone",async()=>{
   const h=harness(mode);await h.start();
   const req={...scope,planet_id:0,construction_type:"clear_deposit_blocker",deposit_id:0,operation_id:"clear"};
   assert.equal((await h.call("queue_construction",{...req,zone_id:0})).status,"invalid_request");
   assert.equal((await h.call("queue_construction",req)).status,"ok");
   assert.equal(h.writes.at(-1)[2].deposit_id,0);
   assert.equal(h.writes.at(-1)[2].zone_id,undefined);
 });
 test(mode+" swapped ID is an unsent argument error, correct binding survives",async()=>{
   const h=harness(mode);await h.start();
   const call=player_id=>h.call("set_empire_control_mode",{...scope,player_id,mode:"native",operation_id:"stop"});
   const n=h.writes.length;
   const wrong=await call(scope.session_id);
   assert.equal(wrong.status,"invalid_request");assert.equal(wrong.data.submitted,false);
   assert.equal(h.writes.length,n);
   assert.equal((await call(scope.player_id)).status,"ok");
 });
 test(mode+" exact visible name handles country 0, duplicate across pages, and no write", async()=>{
   const h=harness(mode);
   const f=()=>h.call("list_empires",{session_id:scope.session_id,empire_name:"格罗联邦"});
   const byName=()=>h.call("list_empires",{session_id:scope.session_id,empire_name:"格罗联邦",limit:100});
   assert.equal((await byName()).data.unique,true);
   const a=(await f()).data;assert.equal(a.ai_candidate,true);assert.equal(a.unique,true);assert.equal(a.empires[0].country_id,0);
   h.duplicate=true;
   assert.equal((await byName()).data.match_count,2);
   const b=(await f()).data;assert.equal(b.match_count,2);assert.equal(b.ai_candidate,false);assert.equal(h.writes.length,0);
 });
 test(mode+" preserves expected old key; mixed read denials isolated",async()=>{
   const h=harness(mode);await h.start();
   const input={...scope,operation_id:"research",area:"society",tech_key:"new",expected_current_tech_key:"old",confirm:true,replace_current:true,cancel_confirm:true};
   assert.equal((await h.call("set_research",{...input,cancel_confirm:false})).status,"invalid_request");
   assert.equal((await h.call("set_research",input)).status,"ok");
   assert.equal(h.writes.at(-1)[2].expected_current_tech_key,"old");assert.equal(h.writes.at(-1)[2].confirm,undefined);
   const b=await h.call("execute_batch",{...scope,queries:["get_status","get_diplomacy","get_research"].map(method=>({method}))});
   assert.equal(b.status,"ok");assert.equal(b.denied[0].index,1);assert.equal(b.results[1].method,"get_research");
 });
 test(mode+" explicit SP domestic actions and survey variants",async()=>{
   const h=harness(mode);await h.start();
   const actions={cast_vote:{vote:"support",resolution_id:0},policy:{group_key:"group",option_key:"option"},hire_leader:{leader_id:0},
    assign_council:{leader_id:0,position_id:0},assign_governor:{leader_id:0,colony_id:0},assign_general:{leader_id:0,army_id:0},
    cancel_queue:{queue_item_id:0},raise_queue:{queue_item_id:0},lower_queue:{queue_item_id:0},tradition:{tradition_key:"key"},
    situation:{situation_id:0,approach_key:"key"}};
   for(const [action,params] of Object.entries(actions)){
     const extra={action,...params,confirm:true,commit:true};
     const input={...scope,...extra,operation_id:action};
     assert.equal((await h.call("set_domain_control",{...input,confirm:undefined})).status,"invalid_request");
     assert.equal((await h.call("set_domain_control",input)).status,"ok");
     assert.deepEqual(h.writes.at(-1),["set_domain_control",action,extra]);
   }
   for(const action of ["auto_survey","research_anomaly"]){
     const extra={action,fleet_id:0,commit:true,...(action==="auto_survey"?{}:{planet_id:0})};
     const input={...scope,...extra,operation_id:action,...(mode==="compact"?{op:"survey"}:{})};
     const name=mode==="compact"?"navigate":"order_survey";
     const queue=await h.call(name,{...input,operation_id:action+"-append",append_queue:true});
      if(action==="auto_survey")assert.equal(queue.status,"invalid_request");
      else{
        assert.equal(queue.status,"ok");
        assert.deepEqual(h.writes.at(-1),["order_survey",action+"-append",{...extra,append_queue:true}]);
      }
      assert.equal((await h.call(name,{...input,append_queue:true,replace_current:true})).status,"invalid_request");
     assert.equal((await h.call(name,{...input,target_system_id:3})).status,"invalid_request");
     assert.equal((await h.call(name,input)).status,"ok");assert.deepEqual(h.writes.at(-1),["order_survey",action,extra]);
   }
   for(const ship_role of ["science","constructor"]){
     const q={...scope,ship_role,...(mode==="compact"?{op:"military"}:{})};
     const quote=await h.call(mode==="compact"?"shipyard":"get_military_ship_build_options",q);
     assert.equal(quote.data.ship_role,ship_role);
     const build=await h.call(mode==="compact"?"build_ship":"build_military_ship",
       {...q,starbase_id:0,design_id:1,build_token:ship_role});
     assert.equal(build.status,"ok");assert.equal(h.writes.at(-1)[2].ship_role,ship_role);
   }
   h.active=false;
   assert.equal((await h.call("set_domain_control",{...scope,...actions.hire_leader,action:"hire_leader",operation_id:"x",confirm:true,commit:true})).status,"unavailable_action");
 });
 test(mode+" SP upgrade requires explicit commit, building, zone and operation",async()=>{
   const h=harness(mode);await h.start();
   const input={...scope,planet_id:0,zone_id:0,building_id:0,operation_id:"up",construction_key:"target",construction_type:"upgrade_building",commit:true};
   for(const key of ["commit","building_id","zone_id","operation_id"]){
     const invalid={...input};delete invalid[key];
     assert.equal((await h.call("queue_construction",invalid)).status,"invalid_request");
   }
   assert.equal((await h.call("queue_construction",input)).status,"ok");
   assert.equal(h.writes.at(-1)[2].building_id,0);
 });
 test(mode+" brief SP status retains release instructions and paired cursor",async()=>{
   const h=harness(mode);await h.start();
   const r=await h.call(mode==="compact"?"session":"get_session",{brief:true,...(mode==="compact"?{op:"session"}:{})});
   assert.equal(r.data.brief,true);
   assert.deepEqual(r.data.resume_pair,{since_revision:5,event_cursor:4});
   assert.equal(r.data.goal_next.stop_action.mode,"native");
   assert.equal(r.data.goal_next.stop_action.session_id,scope.session_id);
 });
 test(mode+" stop fences a queued write; independent reads and duplicate after restart",async()=>{
   const h=harness(mode);await h.start();
   h.before=Promise.withResolvers();h.resume=Promise.withResolvers();
   const input={...scope,planet_id:1,construction_key:"district",construction_type:"district",operation_id:"locked"};
   const waiting=h.call("queue_construction",input);
   await h.before.promise;
   const release=operation_id=>h.call("set_empire_control_mode",{...scope,mode:"native",operation_id});
   const r=await release("release");
   assert.equal(r.data.release_readback.confirmed,true);
   assert.equal(r.data.release_readback.all_orders_visible,false);
   assert.equal(r.data.release_readback.unresolved_operations[0].operation_id,"pending-build");
   h.resume.resolve();assert.equal((await waiting).status,"stop_requested");
   h.restart();
   const q=await release("different");
   assert.equal(q.data.operation_id,"release");assert.equal(q.data.readback_only,true);
   assert.equal(q.data.release_readback.confirmed,true);
   assert.equal((await h.call("queue_construction",input)).status,"stop_requested");
   assert.deepEqual(h.writes.map(x=>x[0]),["observe_empire","set_empire_control_mode","set_empire_control_mode"]);
   const hold=await h.call("set_empire_control_mode",{...scope,mode:"full_control",scope:"full_strategy",country_id:0,confirm:true,operation_id:"fresh"});
   assert.equal(hold.data.goal_next.state,"held");
 });
 test(mode+" explicit unbind only after same-scope confirmed handback with no newer activity",async()=>{
   const h=harness(mode);await h.start();
   const clear=()=>h.call("clear_observation",{...scope,operation_id:"clear"});
   assert.equal((await clear()).status,"stop_requested");
   const stop=await h.call("set_empire_control_mode",{...scope,mode:"native",operation_id:"stop"});
   assert.equal(stop.data.release_readback.confirmed,true);
   h.restart();
   const saved=h.ledger.handback(scope.session_id,scope.player_id);
   saved.confirmed=false;
   assert.equal((await clear()).status,"stop_requested");
   saved.confirmed=true;
   const latest=h.operations[0];
   for(const op of [null,{operation_id:"new"},{readback_confirmed:false},{operation_phase:"submitted"}]){
     h.operations=op?[{...latest,...op}]:[];
     assert.equal((await clear()).status,"stop_requested");
   }
   h.operations=[latest];
   for(const override of [{owner:"dsh"},{generation:2},{country_id:44},{active:true},{fault:"missing"},{new_orders_allowed_by_strategy:true}]){
     h.overrideStrategy=override;assert.equal((await clear()).status,"stop_requested");
   }
   h.overrideStrategy={};
   for(const override of [{native_ai_suppressed:true},{object_overrides:true},{mode:"manual"},{managed_actions:["research"]}]){
     h.overrideControl=override;assert.equal((await clear()).status,"stop_requested");
   }
   h.overrideControl={};
   h.overrideScope={country_id:44};assert.notEqual((await clear()).status,"ok");h.overrideScope={};
   h.overrideSession={session_generation:"2"};h.overrideStrategy={generation:2};
   assert.notEqual((await clear()).status,"ok");
   h.overrideSession={};h.overrideStrategy={};
   h.overrideScope={player_id:scope.player_id+"x"};assert.notEqual((await clear()).status,"ok");h.overrideScope={};
   assert.equal(h.writes.length,3);h.restart();
   const cleared=await clear();
   assert.equal(cleared.status,"ok");
   assert.equal(cleared.result_scope,"singleplayer");
   assert.equal(cleared.data.next_receipt,undefined);
   assert.equal(h.writes.length,4);
   assert.equal(h.ledger.hasScope,false);
 });
 test(mode+" cancelled read can detach only the original inactive AI observer",async()=>{
   const h=harness(mode);
   await h.call("observe_empire",{session_id:scope.session_id,country_id:0});
   const clear=()=>h.call("clear_observation",{...scope,operation_id:"detach"});
   h.lite.lost();
   h.overrideSession={session_generation:"2"};h.overrideStrategy={generation:2};
   assert.equal((await clear()).status,"session_changed");
   h.overrideSession={};h.overrideStrategy={active:true};
   assert.notEqual((await clear()).status,"ok");
   h.overrideStrategy={generation:0,solo_control_version:0};
   h.overrideControl={session_generation:1};
   assert.equal((await clear()).status,"ok");
   assert.equal(h.writes.filter(([m])=>m==="clear_observation").length,1);
 });
 test(mode+" unbind with mismatched generation cannot inherit the previous result scope",async()=>{
   const h=harness(mode);
   await h.call("observe_empire",{session_id:scope.session_id,country_id:0});
   h.clearReply={session_generation:"2"};
   const r=await h.call("clear_observation",{...scope,operation_id:"clear"});
   assert.equal(r.result_scope,"unknown");
 });
 test(mode+" replay of an unacknowledged quiet page cannot restart a stopped Goal",async()=>{
   const h=harness(mode);await h.start();
   const start={...scope,level:"L0",since_revision:5,event_cursor:4,timeout_ms:1000};
   let polls=0;
   h.lite.wait=async()=>{
     polls++;
     return session({level:"L0",is_paused:true,wake_reason:"timeout",events:[],wait_budget_ms:1000,
       continue_from_cursor:6,has_more_events:false});
   };
   const before=await h.call("wait_for_update",start);
   assert.equal(before.data.next_wait.timeout_ms,45000);
   const stop=await h.call("set_empire_control_mode",{...scope,mode:"native",operation_id:"stop"});
   assert.equal(stop.data.release_readback.confirmed,true);
   const after=await h.call("wait_for_update",start);
   assert.equal(polls,1);
   assert.equal(after.data.next_wait,undefined);
   assert.equal(after.data.stop_requested.operation_id,"stop");
   assert.equal(after.data.continue_from_cursor,6);
   assert.equal(after.data.response_retry,true);
   assert.equal(after.data.confirmation_advanced,false);
   const done=await h.call("wait_for_update",{...start,event_cursor:6});
   assert.equal(done.data.wake_reason,"stop_requested");
   assert.equal(done.data.stop_requested.previously_confirmed,true);
   assert.equal(polls,1);
 });
 test(mode+" L0 tokens replay a mixed legacy pair and acknowledge only after reading the page",async()=>{
   const h=harness(mode);
   const bound=await h.call("observe_empire",{session_id:scope.session_id,country_id:0});
   const original=bound.data.next_wait;
   const calls=[];
   const answer=async args=>{
     calls.push(args);
     return {...session({level:"L0",events:[{event:"research_completed",event_cursor:6}],
       continue_from_cursor:6,has_more_events:calls.length===1}),revision:8};
   };
   h.lite.wait=answer;
   const call=args=>h.call("wait_for_update",args);
   const page=await call({next_wait:original});
   assert.equal(page.data.confirmation_advanced,false);
   assert.equal(page.data.next_wait.timeout_ms,1000);
   assert.equal(calls.length,1);
   assert.equal(calls[0].since_revision,5);
   assert.equal(calls[0].event_cursor,4);
   const retry=await call({...scope,level:"L0",since_revision:8,event_cursor:4});
   assert.equal(retry.data.response_retry,true);
   assert.equal(retry.data.confirmation_advanced,false);
   assert.deepEqual(retry.data.events,page.data.events);
   assert.deepEqual(retry.data.next_wait,page.data.next_wait);
   h.restart();
   h.lite.wait=answer;
   const reconnect=await h.call(mode==="compact"?"session":"get_session",{brief:true,...(mode==="compact"?{op:"session"}:{})});
   assert.deepEqual(reconnect.data.next_wait,original);
   assert.equal((await call(reconnect.data.next_wait)).data.response_retry,true);
   const other=await call({wait_token:page.data.next_wait.wait_token,player_id:"another-empire"});
   assert.equal(other.status,"resync_required");
   assert.equal(other.data.confirmation_advanced,false);
   assert.equal(calls.length,1);
   const ack=await call({wait_token:page.data.next_wait.wait_token});
   assert.equal(ack.data.confirmation_advanced,true);
   assert.equal(calls[1].timeout_ms,1000);
   assert.equal(calls[1].since_revision,8);
   assert.equal(calls[1].event_cursor,6);
   const mixed=await call({...scope,level:"L0",since_revision:8,event_cursor:4});
   assert.equal(mixed.status,"resync_required");
   assert.deepEqual(mixed.data.resume_from,{since_revision:8,event_cursor:6});
   assert.equal(calls.length,2);
 });
 test(mode+" handback reports older in-flight IDs separately from the capped operation page",async()=>{
   const h=harness(mode);await h.start();
   h.currentRead={unresolved_count:2,unresolved_operations:[
     {operation_id:"pending-build",method:"queue_construction",operation_phase:"submitted"},
     {operation_id:"old",method:"set_research",operation_phase:"outcome_unknown"}]};
   const stop=await h.call("set_empire_control_mode",{...scope,mode:"native",operation_id:"stop"});
   const report=stop.data.release_readback;
   assert.equal(report.confirmed,true);
   assert.equal(report.all_orders_visible,false);
   assert.equal(report.all_unresolved_visible,true);
   assert.deepEqual(report.unresolved_operations.map(o=>o.operation_id),["pending-build","old"]);
 });
 test(mode+" re-acquisition fences a clear already queued at a confirmed stop",async()=>{
   const h=harness(mode);await h.start();
   await h.call("set_empire_control_mode",{...scope,mode:"native",operation_id:"stop"});
   h.delay="clear_observation";h.before=Promise.withResolvers();h.resume=Promise.withResolvers();
   const pending=h.call("clear_observation",{...scope,operation_id:"concurrent"});
   await h.before.promise;
   const held=await h.call("set_empire_control_mode",{...scope,mode:"full_control",scope:"full_strategy",country_id:0,confirm:true,operation_id:"fresh"});
   assert.equal(held.status,"ok");
   h.resume.resolve();assert.equal((await pending).status,"stop_requested");
   assert.equal(h.writes.some(([m])=>m==="clear_observation"),false);
 });
}
