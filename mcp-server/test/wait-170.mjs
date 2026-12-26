// Offline regression for a shortened session ID, scoped waits and cursor
// delivery. Uses the real wait/ledger paths. No active game or DSH account.
import {test} from "node:test";
import assert from "node:assert/strict";
import {LiteRuntime} from "../dist/lite.js";
import {buildId} from "../dist/protocol.js";
import {WaitWatch,WatchMemory,continueObservation,waitWatch} from "../dist/wait-watch.js";
import {P0} from "../dist/p0.js";
import {PipeError} from "../dist/pipe-client.js";
import {attentionLinks} from "../dist/attention-links.js";
import {registerTools} from "../dist/tools.js";

const scope={session_id:"sp-111-123456789-3",player_id:"observer-sp-111-123456789-3-0-1"};
const input={...scope,level:"L0",since_revision:6,event_cursor:8,timeout_ms:1500};
const signal=new AbortController().signal;
const args={sessionId:scope.session_id,playerId:scope.player_id,signal};
const live=(data={},revision=6)=>({...scope,status:"ok",revision,country_id:0,game_date:"2216.05.05",
  data:{build_id:buildId,session_generation:"3",mode:"singleplayer",is_human_controlled:false,
    writes_allowed:true,event_cursor:8,...data}});
const edge=(n,event,more={})=>({...scope,country_id:0,event_cursor:n,event,...more});
function fixture(request){
  const reader=()=>({close(){},request});
  const lite=new LiteRuntime({toolMode:"full",requestTimeoutMs:2000},async()=>true,reader);
  lite.observed(live());
  return lite;
}

test("a mistyped session cannot invalidate a matching writer or skip its first unread L0 event",async t=>{
  const lite=fixture(async name=>{
    assert.equal(name,"wait_for_update");
    return live({events:[edge(9,"research_completed")],event_cursor:9},7);
  });
  t.after(()=>lite.close());
  const old=lite.version,wrong={...args,sessionId:scope.session_id.slice(0,-6)};
  assert.throws(()=>lite.authorize(live(),"set_research",wrong,old),/request_scope_mismatch/u);
  assert.equal(lite.version,old);
  assert.equal(lite.mismatchedRequest({...live(),status:"session_changed"},wrong),true);
  assert.equal(lite.mismatchedRequest(live({session_generation:"4"}),wrong),false);
  lite.authorize(live(),"set_research",args,old);
  const order={...args,changesState:true,operationId:"original"};
  const pending={...live({submitted:true,do_not_retry:true,operation_id:"original"}),status:"outcome_unknown"};
  assert.equal(lite.pendingNativeOrder(pending,order),true);
  assert.equal(lite.pendingNativeOrder(pending,{...order,operationId:"different"}),false);
  assert.equal(lite.pendingNativeOrder({...pending,data:{...pending.data,submitted:false}},order),false);
  assert.equal((await lite.wait(input,signal)).data.events[0].event_cursor,9);
  lite.lost();
  assert.throws(()=>lite.authorize(live(),"set_research",args,lite.version),e=>e.status==="resync_required");
  assert.throws(()=>lite.authorize(live({session_generation:"4"}),"set_research",args,lite.version),e=>e.status==="session_changed");
  const blocked=await lite.session(signal,{request:async()=>live({next_wait:{wait_token:"obsolete"}})});
  assert.equal(blocked.data.requires_confirmation,true);
  assert.equal(blocked.data.next_wait,undefined);
});

test("same-day completion and idle keep both occurrences but share a single live research lookup",()=>{
  const page=attentionLinks(live({events:[edge(9,"research_completed",{area:"physics"}),
    edge(10,"research_slot_idle",{area:"physics"})]}),true);
  assert.deepEqual(page.data.events.map(e=>e.event_cursor),[9,10]);
  assert.equal(page.data.attention_links.length,1);
  assert.deepEqual(page.data.attention_links[0].arguments,{...scope,area:"physics",limit:3});
});

test("compact route accepts an intact nested legacy continuation but never combines two positions",async t=>{
  const lite=fixture(async()=>live({events:[edge(9,"research_completed",{area:"physics"})],event_cursor:9},7));
  t.after(()=>lite.close());
  let run;
  registerTools({registerTool:(name,spec,handle)=>{
    if(name==="ai_player_wait_for_update")run=async a=>(await handle(spec.inputSchema.parse(a),{signal})).structuredContent;
  }},{},{toolMode:"compact",logEnabled:false},lite);
  assert.equal((await run({next_wait:input,event_cursor:9})).data.reason,"conflicting_wait_positions");
  assert.equal((await run({next_wait:input,session_id:"other"})).status,"invalid_request");
  await assert.rejects(run({next_wait:{...input,timeout_ms:1}}),e=>e.issues?.[0].path.includes("timeout_ms"));
  await assert.rejects(run({next_wait:{...input,watch:{order:true}}}),e=>e.issues?.[0].path.includes("watch"));
  const page=await run({next_wait:input,watch:{domains:["research"]}});
  assert.equal(page.data.wake_reason,"watch_matched");
  assert.equal(page.data.attention_links[0].arguments.area,"physics");
});

test("continuing the same paused date waits for resume and does not issue a clock command",async t=>{
  const polls=[];
  const lite=fixture(async(name,a)=>{
    assert.equal(name,"wait_for_update");
    polls.push(a.parameters);
    assert.ok(polls.length<=3);
    return polls.length<3?live({is_paused:true,pause_source:"player_paused",events:[]}):
      {...live({is_paused:false,events:[edge(9,"game_resumed")],event_cursor:9},8),game_date:"2216.05.06"};
  });
  t.after(()=>lite.close());
  const request={...input,until_game_date:"2216.05.06"};
  const paused=await lite.wait(request,signal);
  assert.equal(paused.data.deadline.cause,"paused");
  const resumed=await lite.wait(request,signal);
  assert.equal(resumed.data.deadline.met,true);
  assert.equal(polls.length,3);
  assert.equal(polls[2].poll_only,undefined);
  assert.equal(resumed.data.events[0].event,"game_resumed");
});

test("recovery captures events after the research scan without acknowledging the live head",async t=>{
  let sessionReads=0;
  const request=async(name,a)=>{
    switch(name){
      case "get_session":return ++sessionReads===3?live({event_cursor:9},7):live();
      case "get_research_control_state":return live({areas:Object.fromEntries(
        ["physics","society","engineering"].map(k=>[k,{control_mode:"native"}]))});
      case "get_status":return live();
      case "get_economy":case "get_colonies":return live({resources:[],colonies:[],colonies_readable:true,
        page:{offset:0,total_entries:0,next_offset:null}});
      case "get_fleets":return live({offset:0,next_offset:null,fleets:[],colonization_orders:[],
        colony_ship_orders:[],terminal_orders:[]});
      case "get_construction_control_state":return live({colonies_readable:true,planets:[]});
      case "get_control_state":return live({bound:true,empire_name:"scope",managed_actions:[]});
      case "get_species":return live({founder_species:{species_id:0}});
      case "wait_for_update":return live({events:a.parameters.event_cursor===8?[edge(9,"research_completed")]:[],
        event_cursor:9},7);
      default:throw Error("Unexpected read: "+name);
    }
  };
  const lite=fixture(request);
  t.after(()=>lite.close());
  lite.lost();
  const recovered=await lite.session(signal,{request});
  assert.equal(recovered.data.resync?.complete,true,JSON.stringify(recovered.data.resync));
  assert.deepEqual(recovered.data.resync.journal,{through:9,collected:9,pending:false,confirmed:8,unread:true});
  const r=await lite.wait(input,signal);
  assert.equal(r.data.events[0].event_cursor,9);
  assert.equal(r.data.confirmation_advanced,undefined);
});

test("L0 catches an otherwise aggregated fleet edge at ID zero, retaining intervening heartbeats",async t=>{
  const requests=[];
  const lite=fixture(async(name,a)=>{
    assert.equal(name,"wait_for_update");
    requests.push(a.parameters.event_cursor);
    if(requests.length===2)assert.equal(a.parameters.return_unread,true);
    const events=requests.length===1?[edge(9,"strategic_heartbeat"),edge(10,"strategic_heartbeat")]:
      [edge(11,"fleet_order_reconfirmed",{fleet_id:0})];
    return live({events,event_cursor:events.at(-1).event_cursor},7+requests.length);
  });
  t.after(()=>lite.close());
  const watch=waitWatch.parse({objects:[{field:"fleet_id",value:0}],events:["not_a_real_event"]});
  const reply=await lite.wait({...input,watch,until_game_date:"2216.05.10"},signal);
  assert.deepEqual(requests,[8,10]);
  assert.equal(reply.data.wake_reason,"watch_matched");
  assert.deepEqual(reply.data.events[0].event_cursors,[9,10]);
  assert.deepEqual(reply.data.watch.matches,[{event_cursors:[11]}]);
  assert.equal(reply.data.watch.unavailable[0].index,0);
  assert.equal(reply.data.deadline.met,false);
  reply.data.next_wait={wait_token:"opaque"};
  const next=continueObservation(reply,{watch:{...watch,rearm:true}}).data.next_wait;
  assert.deepEqual(next,{wait_token:"opaque",watch,until_game_date:"2216.05.10"});
});

test("resource thresholds use native units, verify the MOD key and do not re-fire until crossing or rearmed",async()=>{
  const spec=waitWatch.parse({thresholds:[{resource_key:"mod_ore",field:"stockpile",op:"gte",value:30}]});
  const previous=new WatchMemory();
  const inspect=async (values,rearm=false)=>{
    const watch=new WaitWatch({...spec,rearm},previous);
    for(const [i,stockpile] of values.entries())
      await watch.sample(live({},7+i),async(offset,limit)=>{
        assert.equal(offset,i===0&&!previous.positions.size?0:1);
        if(offset>0)assert.equal(limit,1);
        return live({offset,resources:[{resource_key:"energy",stockpile:500},{resource_key:"mod_ore",stockpile}].slice(offset)});
      });
    return watch.result([],8).matches;
  };
  assert.deepEqual(await inspect([10,30]),[{threshold:0,value:30}]);
  assert.deepEqual(await inspect([50]),[]);
  assert.deepEqual(await inspect([55],true),[{threshold:0,value:55}]);
  assert.deepEqual(await inspect([10,32]),[{threshold:0,value:32}]);
  const cap=new WaitWatch({thresholds:[{field:"starbase_capacity.used",op:"gte",value:3}]},new WatchMemory());
  await cap.sample(live(),async()=>live({starbase_capacity:{capacity:4,used:3}}));
  assert.deepEqual(cap.result([],8).matches,[{threshold:0,value:3}]);
});

test("a cancelled sampler keeps the journal queue and does not consume a crossing",async t=>{
  const ctl=new AbortController();
  let cancelled=false;
  const lite=fixture(async(name,a)=>{
    if(name==="wait_for_update"){
      const events=a.parameters.event_cursor===8?[edge(9,"strategic_heartbeat")]:[];
      return live({events,event_cursor:9},7);
    }
    assert.equal(name,"get_economy");
    if(!cancelled){cancelled=true;ctl.abort();}
    return live({offset:0,population:130},7);
  });
  t.after(()=>lite.close());
  const wait={...input,watch:{thresholds:[{field:"population",op:"gt",value:120}]}};
  await assert.rejects(lite.wait(wait,ctl.signal),e=>e.status==="cancelled");
  const r=await lite.wait(wait,signal);
  assert.equal(r.data.wake_reason,"watch_matched");
  assert.equal(r.data.events[0].event_cursor,9);
  assert.equal(r.data.watch.matches[0].value,130);
});

test("clock changes use the native L0 reading and keep matching the original selected event, including budgeted fields",async t=>{
  const watch=waitWatch.parse({thresholds:[{field:"game_speed",op:"changed"},{field:"is_paused",op:"eq",value:true}],
    objects:[{field:"native_alert_key",value:"alert_unlock_tradition"}],events:["design_commit_completed"]});
  assert.throws(()=>waitWatch.parse({thresholds:[{field:"game_speed",op:"changed",value:1}]}));
  assert.throws(()=>waitWatch.parse({thresholds:[{field:"stockpile",op:"gte"}]}));
  let speed=2;
  const lite=fixture(async(name,a)=>{
    assert.equal(name,"wait_for_update");
    const first=a.parameters.event_cursor===8;
    const events=first?[edge(9,"design_commit_completed",{design_id:0})]:[
      edge(10,"attention_opened",{attention_id:"a-0-tradition_available-0",source:"research_traditions",
        type:"tradition_available",native_alert_key:"alert_unlock_tradition",tradition_key:"mod_tradition_0"})];
    return live({events,event_cursor:first?9:10,game_speed:speed,is_paused:!first},first?7:8);
  });
  t.after(()=>lite.close());
  const a=await lite.wait({...input,watch},signal);
  assert.equal(a.data.watch.sampling.values[0].baseline,true);
  assert.deepEqual(a.data.watch.matches,[{event_cursors:[9]}]);
  speed=4;
  const b=await lite.wait({...input,watch,event_cursor:9,since_revision:a.revision},signal);
  assert.equal(b.data.watch.sampling.method,"journal");
  assert.deepEqual(b.data.watch.matches,[{threshold:0,previous:2,value:4},{threshold:1,value:true},{event_cursors:[10]}]);
  assert.equal(b.data.events[0].tradition_key,"mod_tradition_0");
});

test("change baselines survive timely reads and moved MOD offsets without treating unusable limits as zero",async()=>{
  const memory=new WatchMemory();
  const rules=waitWatch.parse({thresholds:[{resource_key:"alloys",field:"stockpile",op:"changed"},
    {resource_key:"alloys",field:"stockpile_ratio",op:"gte",value:0.9},
    {field:"naval_capacity.remaining",op:"lte",value:0},{field:"starbase_capacity.remaining",op:"lte",value:0}]});
  const seen=[];
  const read=async(rows)=>{
    const w=new WaitWatch(rules,memory);
    await w.sample(live(),async(offset,limit)=>{
      seen.push([offset,limit]);
      return live({naval_capacity:{remaining_raw:100000,raw_scale:100000},starbase_capacity:{capacity:3,used:2},
        page:{offset,next_offset:null},resources:rows.slice(offset,offset+limit)});
    });
    return w.result([],8);
  };
  const mod={resource_key:"mod_x",stockpile:32000};
  let r=await read([mod,{resource_key:"alloys",stockpile:0,stockpile_max:null}]);
  assert.deepEqual(r.matches,[]);
  assert.equal(r.unavailable[0].index,1);
  r=await read([{resource_key:"alloys",stockpile:90,stockpile_max:100},mod]);
  assert.deepEqual(r.matches,[{threshold:0,previous:0,value:90},{threshold:1,value:0.9}]);
  assert.deepEqual(seen,[[0,100],[1,1],[0,100]]);
  assert.deepEqual((await read([{resource_key:"alloys",stockpile:90,stockpile_max:100}])).matches,[]);
});

test("trimmed high-detail receipts retain order identity and report matches against raw selected rows",async t=>{
  const fields=Object.fromEntries(["observed_terms","truce_before","truce_after","effect_before",
    "effect_after","reply_source","settlement_attribution","relation_field"].map(name=>[name,"a".repeat(242)]));
  const item=edge(9,"diplomatic_proposal_resolution",{...fields,proposal_id:0,operation_id:"proposal-0",
    order_id:0,operation_phase:"outcome_unknown",completion_confirmed:false,do_not_retry:true});
  const lite=fixture(async()=>live({events:[item],event_cursor:9},7));
  t.after(()=>lite.close());
  const r=await lite.wait({...input,watch:{objects:[{field:"proposal_id",value:0}]}},signal);
  const shown=r.data.events[0];
  assert.equal(shown.readback_required,true);
  for(const k of ["event","event_cursor","order_id","operation_id","operation_phase","completion_confirmed","do_not_retry"])
    assert.equal(shown[k],item[k],k);
  assert.deepEqual(r.data.watch.matches,[{event_cursors:[9]}]);
});

test("an expired optional read cannot confirm an intervening pulse or disarm a threshold",async t=>{
  let expire=true;
  const lite=fixture(async(name,a)=>{
    if(name==="wait_for_update"){
      const events=a.parameters.event_cursor===8?[edge(9,"strategic_heartbeat")]:[];
      return live({events,event_cursor:9},7);
    }
    assert.equal(name,"get_economy");
    if(expire)throw new PipeError("request_timeout","read timed out");
    return live({population:130},7);
  });
  t.after(()=>lite.close());
  const watch={thresholds:[{field:"population",op:"gt",value:120}]};
  const req={...input,watch,until_game_date:"2216.05.15"};
  const a=await lite.wait(req,signal);
  assert.equal(a.data.read_status,"request_timeout");
  assert.equal(a.data.event_cursor,8);
  assert.equal(a.revision,6);
  assert.equal(a.data.has_more_events,true);
  assert.equal(a.data.watch.unavailable[0].reason,"not_sampled");
  expire=false;
  const b=await lite.wait(req,signal);
  assert.equal(b.data.events[0].event_cursor,9);
  assert.deepEqual(b.data.watch.matches,[{threshold:0,value:130}]);
});

test("sparse resource subscriptions recheck only their spans after discovery",async()=>{
  const memory=new WatchMemory(),requests=[];
  const rows=Array.from({length:260},(_,i)=>({resource_key:"mod_"+i,stockpile:i}));
  const rules=waitWatch.parse({thresholds:[2,240].map(i=>({field:"stockpile",resource_key:"mod_"+i,op:"changed"}))});
  for(let round=0;round<2;round++){
    const w=new WaitWatch(rules,memory);
    await w.sample(live(),async(offset,limit)=>{
      requests.push([offset,limit]);
      return live({page:{offset,next_offset:offset+limit<rows.length?offset+limit:null},resources:rows.slice(offset,offset+limit)});
    });
    const d=w.result([],8);
    assert.equal(d.unavailable.length,0);
    assert.equal(d.accepted.thresholds,2);
  }
  assert.deepEqual(requests,[[0,100],[100,100],[200,100],[2,1],[240,1]]);
});

test("paired wait reports only the Host's current Hold and drains from the original cursor",async t=>{
  const who={session_id:"mp-a",player_id:"p0-mp-a",country_id:0,world_id:"w"};
  const p0={...who,a:1,b:2,c:0,role:"host",owner_verified:true,world_verified:true,members_verified:true,
    ai_verified:true,connection_verified:true,hold_operation_id:"hold",control_version:5};
  const lite=new LiteRuntime({toolMode:"full"});
  t.after(()=>lite.close());
  let measure=false,paused,abort,war=null,warReads=0;
  const bridge={continuity:{p0Wait:(_s,_i,read)=>read(),p0Stop:()=>undefined,p0Original:()=>undefined},
    async request(method,a){
      const r={...live({mode:"multiplayer",is_multiplayer:true,p0,experiment:"p0"}),...who};
      if(method==="get_session")return r;
      if(method==="get_wars"){
        assert.equal(a.playerId,"paired-read-"+who.session_id);
        assert.equal(a.changesState,false);
        assert.deepEqual(a.parameters,{});
        warReads++;
        return {...r,player_id:a.playerId,data:{...r.data,experiment:"paired_read",writes_allowed:false,
          wars_available:war!==null,at_war:war??false,wars:[]}};
      }
      if(measure&&method==="get_economy"){
        assert.equal(a.playerId,"paired-read-"+who.session_id);
        assert.equal(a.changesState,false);
        return {...r,player_id:a.playerId,data:{...r.data,experiment:"paired_read",writes_allowed:false,
          population:160,resources:[],offset:0,next_offset:null}};
      }
      assert.equal(method,"get_control_state");
      assert.equal(a.parameters.event_cursor,8);
      abort?.abort();
      Object.assign(r.data,{world_id:who.world_id,state_revision:7,continue_from_cursor:10,
        is_paused:paused,game_speed:3,clock_scope:"shared_game_clock",at_war:true,
        wake_reason:"p0_change",events:[{event:"simulation_day",event_cursor:9},
          {event:"operation_result",operation_id:"op",event_cursor:10}]});
      if(measure){r.data.events.pop();r.data.continue_from_cursor=9;}
      if(war===true){
        r.data.events.push({event:"attention_opened",source:"war_participation",event_cursor:11});
        r.data.continue_from_cursor=11;
      }
      return r;
    }};
  const p=new P0(bridge,lite);
  const reply=await p.waitForUpdate({...input,...who,watch:{objects:[{field:"operation_id",value:"op"}]}},signal);
  assert.deepEqual(reply.data.watch.matches,[{event_cursors:[10]}]);
  assert.deepEqual(reply.data.events.map(e=>e.event_cursor),[9,10]);
  const epoch=lite.readVersion;
  await p.waitForUpdate({...input,...who},signal);
  measure=true;
  const measured=await p.waitForUpdate({...input,...who,watch:{thresholds:[
    {field:"population",op:"gte",value:150}]}},signal);
  assert.equal(measured.data.wake_reason,"watch_matched");
  assert.equal(measured.data.watch.matches[0].value,160);
  assert.equal(measured.data.events[0].event_cursor,9);
  assert.equal(warReads,0);
  paused=true;
  const deadline={...input,...who,until_game_date:"2216.05.06",watch:{thresholds:[
    {field:"is_paused",op:"changed"},{field:"at_war",op:"eq",value:false}]}};
  const a=await p.waitForUpdate(deadline,signal);
  assert.equal(a.data.wake_reason,"game_date_blocked");
  assert.equal(a.data.deadline.cause,"paused");
  assert.equal(a.data.is_paused,true);
  assert.equal(a.data.watch.unavailable[0].index,1);
  assert.equal(a.data.watch.unavailable[0].reason,"wars_unavailable");
  assert.equal(a.data.at_war,undefined);
  paused=false;
  abort=new AbortController();
  await assert.rejects(p.waitForUpdate(deadline,abort.signal),e=>e.status==="cancelled");
  abort=undefined;
  const b=await p.waitForUpdate(deadline,signal);
  assert.equal(b.data.wake_reason,"game_resumed");
  assert.equal(b.data.game_speed,3);
  assert.equal(b.data.deadline.met,false);
  assert.deepEqual(b.data.watch.matches,[{threshold:0,previous:true,value:false}]);
  measure=false;
  war=false;
  const warWatch={...input,...who,watch:{thresholds:[{field:"at_war",op:"changed"}]}};
  const base=await p.waitForUpdate(warWatch,signal);
  assert.equal(base.data.at_war,false);
  assert.equal(base.data.watch.sampling.method,"get_wars");
  assert.equal(base.data.watch.sampling.values[0].baseline,true);
  const reads=warReads;
  const repeated=await p.waitForUpdate(warWatch,signal);
  assert.equal(warReads,reads);
  assert.equal(repeated.data.watch.sampling.war_sample.reused,true);
  war=true;
  const active=await p.waitForUpdate(warWatch,signal);
  assert.equal(warReads,reads+1);
  assert.deepEqual(active.data.watch.matches,[{threshold:0,previous:false,value:true}]);
  assert.equal(active.data.at_war,true);
  assert.equal(lite.readVersion,epoch);
});
