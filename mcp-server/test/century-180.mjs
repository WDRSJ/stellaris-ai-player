// Offline single-player contract fixture. Only pipe replies and the sequence of
// client choices are inputs. No game, desktop, model or wall-clock schedule.
// Run this file unchanged against the unpacked distribution's mcp-server/dist.
import test from "node:test";
import assert from "node:assert/strict";
import {mkdtempSync,rmSync,statSync} from "node:fs";
import {tmpdir} from "node:os";
import {join} from "node:path";
import {buildId,responseSchema} from "../dist/protocol.js";
import {Delivery,gameDay} from "../dist/l0-delivery.js";
import {LiteRuntime} from "../dist/lite.js";
import {Continuity} from "../dist/continuity.js";
import {PipeError} from "../dist/pipe-client.js";
import {registerTools} from "../dist/tools.js";
import {waitWatch} from "../dist/wait-watch.js";

const signal=new AbortController().signal;
const who={session_id:"sp-77-20890-1",player_id:"observer-sp-77-20890-1-0-1"};
const args={sessionId:who.session_id,playerId:who.player_id,signal};
const date=m=>String(2200+Math.floor(m/12))+"."+String(1+m%12).padStart(2,"0")+".01";
const size=v=>Buffer.byteLength(JSON.stringify(v));
const stage=m=>1+(m-1)%24;
const group=m=>Math.floor((m-1)/24);
const event=(cursor,name,m,fields={})=>({...who,country_id:0,event:name,event_cursor:cursor,
  game_date:date(m),...fields});
const frame=(m,data={},cursor=m)=>responseSchema.parse({
  protocol_version:1,request_id:"sample-"+m,...who,country_id:0,status:"ok",revision:m+1,game_date:date(m),
  data:{mode:"singleplayer",is_multiplayer:false,session_generation:"1",writes_allowed:true,
    is_human_controlled:false,game_clock_available:true,is_paused:false,build_id:buildId,event_cursor:cursor,...data}
});
function scratch(t){
  const path=mkdtempSync(join(tmpdir(),"century-"));
  t.after(()=>rmSync(path,{recursive:true,force:true}));
  return path;
}
const query=(m=0)=>({...who,since_revision:m+1,event_cursor:m,level:"L0",timeout_ms:2500});
function runtime(request){
  return new LiteRuntime({toolMode:"full",requestTimeoutMs:3000},async()=>true,()=>({request,close(){}}));
}
function listeners(request,continuity){
  const lite=runtime(request),table=new Map();
  registerTools({registerTool:(name,spec,handler)=>table.set(name,{spec,handler})},
    {request,continuity},{toolMode:"full",logEnabled:false},lite);
  return {lite,async call(name,params){
    const {spec,handler}=table.get("ai_player_"+name);
    const answer=(await handler(spec.inputSchema.parse(params),{signal})).structuredContent;
    assert.ok(answer,"structured "+name);
    return answer;
  }};
}

// Repeated 24-month episodes give identical work at the beginning, middle
// and end. One occurrence per boundary. The second copy at step 23 is a
// duplicate transport row, not a second event. Quiet rows carry real dates.
const restartMonths=new Set([12,588,600,1188,1200]);
const subscription=waitWatch.parse({
  events:["research_slot_idle","colony_roster_added","war_declared","fleet_arrived","fleet_engaged",
    "colony_occupation_changed","research_completed","peace_settlement_readback","war_ended",
    "construction_completed","colony_ownership_changed"],
  thresholds:[{field:"at_war",op:"changed"},{field:"stockpile",resource_key:"alloys",op:"gte",value:1000}]
});
function occurrence(m){
  const g=group(m),p=stage(m),war_id=700+g;
  const edge=(name,extra)=>event(m,name,m,extra);
  switch(p){
    case 1:return edge("research_slot_idle",{area:"physics"});
    case 4:return edge("colony_roster_added",{planet_id:g});
    case 6:return edge("war_declared",{war_id});
    case 7:return edge("fleet_arrived",{fleet_id:0,system_id:100+g,operation_id:"move-"+g});
    case 10:return edge("fleet_engaged",{fleet_id:0,war_id});
    case 12:return edge("colony_occupation_changed",{planet_id:0,planet_controller_country_id:1});
    case 15:return edge("research_completed",{area:"physics",tech_key:"sample_"+g,operation_id:"tech-"+g});
    case 19:return edge("peace_settlement_readback",{war_id,terms_confirmed:true});
    case 20:return edge("war_ended",{war_id,war_end_confirmed:true});
    case 22:return edge("construction_completed",{planet_id:g,queue_item_id:200+g,
      operation_id:"build-"+g,completion_confirmed:true});
    case 24:return edge("colony_ownership_changed",{planet_id:0,planet_owner_country_id:g%2});
    default:return edge(p%2?"strategic_heartbeat":"ship_idle",{interval_days:30});
  }
}
function command(e,g){
  if(e==="research_slot_idle")return {method:"set_research",operation_id:"tech-"+g,
    params:{area:"physics",tech_key:"sample_"+g}};
  if(e==="colony_roster_added")return {method:"queue_construction",operation_id:"build-"+g,
    params:{planet_id:g,construction_type:"district",construction_key:"sample_district"}};
  if(e==="war_declared")return {method:"order_fleet_move",operation_id:"move-"+g,
    params:{fleet_id:0,target_system_id:100+g}};
}

function scenario(dir){
  let m=0,active=false,consumer,connection,received=0,economyReads=0;
  const orders=new Map(),writes=[];
  const control=()=>({mode:active?"full_control":"native",bound:true,managed_actions:[],
    full_strategy:{country_id:0,active,new_orders_allowed_by_strategy:active,generation:1,
      owner:active?"dsh":"native",fault:null}});
  const request=async(method,a)=>{
    a.beforeSend?.();
    const p=a.parameters??{},id=a.operationId,g=group(m),step=stage(m);
    const live=(data={})=>frame(m,{at_war:step>=6&&step<20,...data});
    if(method==="wait_for_update"){
      assert.equal(a.changesState,false);
      assert.equal(a.sessionId,who.session_id);
      assert.equal(a.playerId,who.player_id);
      assert.equal(p.event_cursor,m-1,"a wait advanced past an unread boundary");
      assert.equal(p.since_revision,m);
      const row=occurrence(m);
      received++;
      return live({events:step===23?[row,{...row}]:[row],game_days_advanced:30});
    }
    if(method==="get_economy"){
      assert.equal(a.changesState,false);
      economyReads++;
      const rows=[{resource_key:"energy",stockpile:1300+m},
        {resource_key:"alloys",stockpile:[8,9].includes(step)?1000+g:150+m%500}];
      const offset=p.offset??0;
      return live({offset,resources:rows.slice(offset,offset+p.limit),next_offset:null});
    }
    if(method==="get_session"){
      const r=live({writer_resumed:true,control_readback:control()});
      consumer.accept(method,r);
      return r;
    }
    if(method==="observe_empire"){
      const r=live();consumer.accept(method,r);return r;
    }
    if(method==="set_empire_control_mode"){
      active=p.mode==="full_control";
      return live({operation_id:id,mode:p.mode,full_strategy:control().full_strategy,readback_confirmed:true});
    }
    if(method==="get_control_state"){
      const item=orders.get(p.operation_id);
      return live({...control(),operations:item?[{...item}]:[],operation_count:item?1:0});
    }
    if(!a.changesState||!active||!["set_research","queue_construction","order_fleet_move"].includes(method))
      throw Error("Unexpected request "+method);
    writes.push(id);
    const row={operation_id:id,method,operation_phase:"accepted",operation_confirmed:false,
      submitted:true,completion_confirmed:false,status:"queued"};
    if(method==="queue_construction")Object.assign(row,{queue_item_id:200+g,charge_confirmed:true});
    orders.set(id,row);
    return live(row);
  };
  function connect(){
    connection?.lite.close();
    consumer=new Continuity(dir);
    connection=listeners(request,consumer);
  }
  connect();
  return {
    async start(){
      const observe=await connection.call("observe_empire",{session_id:who.session_id,country_id:0});
      assert.deepEqual(observe.data.l0_pair,{since_revision:1,event_cursor:0});
      const hold=await connection.call("set_empire_control_mode",{...who,country_id:0,mode:"full_control",
        scope:"full_strategy",confirm:true,operation_id:"hold"});
      assert.equal(hold.data.goal_next.state,"held");
      return observe.data.next_wait;
    },
    advance(month){
      assert.equal(month,m+1);
      m=month;
      const id=occurrence(m).operation_id;
      if(id){
        assert(orders.has(id),id+" completion before dispatch");
        Object.assign(orders.get(id),{operation_phase:"completed",status:"completed",
          operation_confirmed:true,completion_confirmed:true});
      }
    },
    wait:async input=>connection.call("wait_for_update",input),
    send:order=>connection.call("submit_orders",{...who,batch_id:"cycle-"+group(m),orders:[order]}),
    async receipt(ids){
      const r=await connection.call("get_control_state",{...who,operation_ids:ids});
      assert.equal(r.status,"ok");
      assert.equal(r.data.readback_only,true);
      return r.data.results;
    },
    async resume(){
      const ids=[],tokens=new Set();
      let params={resume_orders:true};
      while(params){
        const r=await connection.call("get_control_state",{...who,...params});
        assert.equal(r.status,"ok");
        assert.equal(r.data.readback_only,true);
        assert(!r.data.readback_incomplete);
        assert(r.data.results.length>0&&r.data.results.length<=8);
        for(const row of r.data.results){
          assert.equal(row.operation_phase,"completed");
          ids.push(row.operation_id);
        }
        params=r.data.next_receipt?.params;
        if(params){
          assert(params.order_cursor&&!tokens.has(params.order_cursor));
          tokens.add(params.order_cursor);
        }
        assert(ids.length<=writes.length,"pagination repeated a receipt");
      }
      return ids;
    },
    diagnostics:()=>connection.lite.diagnostics(frame(m)),
    async restart(){
      connect();
      const snap=await request("get_session",{});
      assert(consumer.ready);
      assert(snap.data.unacknowledged_pair);
      connection.lite.observed(snap);
      return snap.data.next_wait;
    },
    get received(){return received;},get economy(){return economyReads;},
    writes,orders,close:()=>connection.lite.close()
  };
}

const quantiles=list=>{
  const sorted=list.toSorted((a,b)=>a-b);
  const at=p=>+sorted[Math.ceil(p*list.length)-1].toFixed(4);
  return {n:list.length,p50:at(.5),p95:at(.95),max:at(1)};
};
function verifyWake(d,early,m){
  assert.equal(d.deadline.met,!early);
  assert.equal(d.wake_reason,early?"watch_matched":"game_date_reached","month "+m);
  assert.equal(d.quiet,!early);
  assert.equal(d.watch.matches.length>0,early);
}
function verifyDispatch(ids){
  assert.equal(ids.length,150,"missing or surplus order");
  assert.equal(new Set(ids).size,150,"duplicate original order");
}
async function measure(t){
  const dir=scratch(t),s=scenario(dir);
  const durations=[],payload=[],snapshots=[],times=[],receiptTime=[],receiptSize=[];
  let next,quiet=0,wakes=0,seen=0,dupes=0,alloys=0,war=0,peak=0,stored=0,rss=0;
  try{
    next=await s.start();
    assert(next?.wait_token);
    for(let m=1;m<=1200;m++){
      const p=stage(m),g=group(m),expected=occurrence(m);
      const early=[1,4,6,7,8,10,12,15,19,20,22,24].includes(p);
      s.advance(m);
      const input={wait_token:next.wait_token,timeout_ms:2500,watch:subscription,until_game_date:date(early?m+2:m)};
      const start=performance.now();
      const answer=await s.wait(input);
      const elapsed=performance.now()-start;
      const d=answer.data;
      assert.equal(answer.status,"ok",JSON.stringify(d).slice(0,400));
      assert.equal(answer.game_date,date(m));
      assert.equal(gameDay(answer.game_date)-gameDay(date(0)),30*m);
      assert.equal(d.event_cursor,m);
      assert.equal(d.confirmed_cursor,m-1);
      assert.equal(d.has_more_events,false);
      assert.equal(d.allow_historical_replay,false);
      assert.equal(d.response_retry,undefined);
      assert.equal(d.duplicates_filtered,p===23?1:0);
      dupes+=d.duplicates_filtered;
      verifyWake(d,early,m);
      const matched=d.watch.matches;
      const threshold=matched.find(x=>x.threshold===1);
      assert.equal(threshold?.value,p===8?1000+g:undefined,"resource transition "+m);
      if(threshold)alloys++;
      const changed=matched.find(x=>x.threshold===0);
      assert.equal(changed?.value,p===6?true:p===20?false:undefined,"war transition "+m);
      if(changed)war++;
      const eventMatch=matched.find(x=>x.event_cursors);
      assert.deepEqual(eventMatch?.event_cursors,early&&p!==8?[m]:undefined);
      assert.equal(d.events.length,expected.event==="ship_idle"?0:1);
      if(d.events.length){
        const row=d.events[0];
        assert.equal(row.event,expected.event);
        assert.equal(row.event_cursor,m);
        assert.equal(row.game_date,date(m));
        if(expected.operation_id)assert.equal(row.operation_id,expected.operation_id);
        seen++;
      }
      const before=s.writes.length;
      if(early){
        wakes++;
        const row=d.events[0],order=command(row?.event,g);
        if(order){
          const sent=await s.send(order);
          assert.equal(sent.data.results[0].status,"ok",JSON.stringify(sent).slice(0,600));
          assert.equal(s.writes.length,before+1);
          const replay=await s.send(order);
          assert.equal(replay.data.results[0].readback_only,true);
          assert.equal(s.writes.length,before+1,"duplicate dispatch");
        }
        if(row?.operation_id){
          const beforeRead=performance.now();
          const [done]=await s.receipt([row.operation_id]);
          receiptTime.push(performance.now()-beforeRead);
          receiptSize.push(size(done));
          assert.equal(done.operation_id,row.operation_id);
          assert.equal(done.operation_phase,"completed");
          assert.equal(done.completion_confirmed,true);
        }
      }else{
        quiet++;
        assert.equal(s.writes.length,before);
      }
      times.push(performance.now()-start);
      durations.push(elapsed);
      payload.push(size(answer));
      next=d.next_wait;
      assert(next?.wait_token);
      const diag=s.diagnostics();
      assert.equal(diag.collected_cursor,m);
      // The ledger retains the durable ACK, while a fresh in-process
      // collector explicitly labels its initial baseline as unverified.
      const resumed=restartMonths.has(m-1);
      assert.equal(diag.confirmed_cursor,resumed?null:m-1);
      assert.equal(d.history_before_cursor_unverified,resumed?m-1:undefined);
      assert.equal(diag.backlog_records,d.events.length);
      peak=Math.max(peak,diag.buffer_event_bytes);
      stored=Math.max(stored,statSync(join(dir,"consumer.json")).size);
      if(m%24===0)rss=Math.max(rss,process.memoryUsage.rss());
      if(restartMonths.has(m)){
        const pending=[...s.orders.values()].filter(r=>!r.completion_confirmed).map(r=>r.operation_id);
        const ids=["tech-"+g,"build-"+g,"move-"+g];
        const rows=await s.receipt(ids);
        assert.deepEqual(rows.map(r=>r.operation_id),ids);
        assert.deepEqual(rows.map(r=>r.operation_phase),p===12?["accepted","accepted","completed"]:
          ["completed","completed","completed"]);
        assert.deepEqual(pending,p===12?ids.slice(0,2):[]);
        assert.equal(s.writes.length,(g+1)*3);
        assert.equal(wakes,12*g+(p===12?7:12));
        assert.equal(seen,19*g+(p===12?10:19));
        snapshots.push({m,wakes,seen,orders:s.writes.length,pending:pending.length,
          checkpoint:statSync(join(dir,"consumer.json")).size,registry:statSync(join(dir,"order-batches/batches.jsonl")).size});
        const oldInput=await s.restart();
        const replay=await s.wait(oldInput);
        assert.equal(replay.data.response_retry,true);
        assert.deepEqual(replay.data.events,d.events);
        assert.equal(replay.data.confirmation_advanced,false);
        assert.equal(s.received,m);
        assert.deepEqual(await s.receipt(ids),rows);
      }
    }
    assert.equal(s.received,1200);
    assert.equal(s.economy,650);
    assert.equal(receiptTime.length,150);
    const all=await s.resume();
    assert.equal(all.length,150);
    assert.deepEqual(all,s.writes.toReversed());
    verifyDispatch(s.writes);
    assert.equal(quiet,600);
    assert.equal(wakes,600);
    assert.equal(war,100);
    assert.equal(alloys,50);
    assert.equal(dupes,50);
    assert.equal(seen,950); // Five idle-only months per episode are aggregated.
    return {build:buildId,runtime:process.version,months:s.received,quiet,wakes,seen,dupes,alloys,war,
      samples:s.economy,orders:s.writes.length,wait_ms:quantiles(durations),cycle_ms:quantiles(times),
      receipt_ms:quantiles(receiptTime),receipt_row_bytes:quantiles(receiptSize),
      head_ms:quantiles(times.slice(0,240)),tail_ms:quantiles(times.slice(-240)),
      page_bytes:quantiles(payload),peak_buffer_bytes:peak,peak_cursor_file_bytes:stored,
      peak_rss_bytes:process.resourceUsage().maxRSS*1024,sampled_rss_bytes:rss,snapshots};
  }finally{s.close();}
}

// Measured first on the 1.7.0 distribution, Node 22.22.0, three identical
// 1200-month trials. Cycle p50 [6.9596, 7.3294, 7.0441] ms, p95 [10.7799,
// 11.9214, 10.5983] ms. Peak RSS 149045248 B. Max page/cursor/order bytes
// 2756/2243/39620. Steady-state waits durably replace the checkpoint twice.
// Allow ~4x latency for CI storage, 2x RSS for GC and clean checkouts,
// and round measured sizes up to the next power of two. Check late-window
// slowdown separately from absolute latency to catch accumulating work.
const budgets={median:32,p95:48,tailFloor:24,tailFactor:3,rss:300*1024**2,page:4096,cursor:4096,orders:65536};
test("century: 1200 month boundaries with decision wakes, dated waits and original orders",async t=>{
  const runs=[];
  for(let trial=1;trial<=3;trial++){
    const data=await measure(t);
    t.diagnostic(JSON.stringify({trial,...data}));
    assert(data.peak_rss_bytes<=budgets.rss);
    assert(data.peak_buffer_bytes<=budgets.page);
    assert(data.page_bytes.max<=budgets.page);
    assert(data.peak_cursor_file_bytes<=budgets.cursor);
    assert(data.snapshots.every(s=>s.registry<=budgets.orders));
    runs.push(data);
  }
  const median=f=>quantiles(runs.map(f)).p50;
  assert(median(r=>r.cycle_ms.p50)<=budgets.median,"cycle median exceeded budget");
  assert(median(r=>r.cycle_ms.p95)<=budgets.p95,"cycle P95 exceeded budget");
  assert(median(r=>r.tail_ms.p95)<=Math.max(budgets.tailFloor,median(r=>r.head_ms.p95)*budgets.tailFactor),
    "last 20 years slowed down");
});

test("century: duplicate order detection is sensitive to a replay with the correct total count",()=>{
  const ids=Array.from({length:150},(_,i)=>"order-"+i);
  verifyDispatch(ids);
  ids[149]=ids[0];
  assert.throws(()=>verifyDispatch(ids),/duplicate original order/u);
});

test("century: loss of a paid receipt across a restart never submits the intent twice",async t=>{
  const s=scenario(scratch(t));
  t.after(()=>s.close());
  let next=await s.start();
  const order=command("colony_roster_added",0);
  for(let m=1;m<=4;m++){
    s.advance(m);
    const r=await s.wait({wait_token:next.wait_token,until_game_date:date(m),watch:subscription});
    assert.equal(r.status,"ok");
    next=r.data.next_wait;
  }
  const sent=await s.send(order);
  assert.equal(sent.data.results[0].status,"ok");
  const id=order.operation_id;
  assert.equal(s.orders.get(id).charge_confirmed,true);
  const saved=s.orders.get(id);
  s.orders.delete(id);
  await s.restart();
  const unknown=await s.send(order);
  assert.equal(unknown.data.results[0].status,"outcome_unknown");
  assert.equal(unknown.data.results[0].do_not_retry,true);
  assert.equal((await s.receipt([id]))[0].do_not_retry,true);
  assert.deepEqual(s.writes,[id]);
  const conflict=await s.send({...order,params:{...order.params,planet_id:91}});
  assert.equal(conflict.data.results[0].reason,"operation_id_conflict");
  s.orders.set(id,saved);
  assert.equal((await s.receipt([id]))[0].operation_phase,"accepted");
  assert.deepEqual(s.writes,[id]);
});

test("century: journal loss, conflicting repeats and reordering cannot skip a fact",()=>{
  const first=event(1,"research_completed",1);
  const second=event(2,"war_declared",2);
  const flow=new Delivery(0,1,()=>0,()=>true,e=>e);
  const accept=events=>flow.collect(frame(2,{events}),()=>true);
  for(const bad of [[first],[second],[second,first],[first,{...first,event:"war_ended"},second]]){
    assert.throws(()=>accept(bad),e=>e.status==="invalid_pipe_response");
    assert.equal(flow.collected,0);
    assert.equal(flow.confirmed,0);
    assert.equal(flow.pending,false);
  }
  accept([first,{...first},second]);
  const good=flow.page(date(2),3);
  assert.equal(good.duplicates_filtered,1);
  assert.deepEqual(good.events.map(e=>e.event),["research_completed","war_declared"]);
  flow.acknowledge(2,2);
  assert.equal(flow.confirmed,0);
  assert.deepEqual(flow.page(date(2),3),good);
  flow.acknowledge(2,3);
  assert.equal(flow.confirmed,2);
  assert.equal(flow.pending,false);
  assert.throws(()=>flow.collect(frame(1,{events:[]}),()=>true),e=>e.status==="session_changed");
});

test("century: overwritten ring labels critical loss and drains a bounded backlog exactly once",()=>{
  const flow=new Delivery(0,1,()=>0,()=>true,e=>({event:e.event,event_cursor:e.event_cursor}));
  const validate=e=>e.session_id===who.session_id&&e.player_id===who.player_id;
  flow.collect(frame(140,{resync_required:true,critical_lost_through:6,recovery_through:12,
    recovered_critical:[event(11,"war_declared",11,{critical:true})]}),validate);
  const append=to=>{
    const rows=Array.from({length:to-flow.collected},(_,i)=>event(flow.collected+i+1,"fleet_arrived",to));
    assert(rows.length<=128);
    flow.collect(frame(to,{events:rows}),validate);
  };
  for(let to=140;to<=780;to+=128)append(to);
  assert.equal(flow.full,true);
  assert(flow.collected<780);
  const got=[];
  for(let pass=0;pass<900;pass++){
    if(!flow.full&&flow.collected<780)append(780);
    if(!flow.pending&&flow.collected===780)break;
    const page=flow.page(date(780),flow.revision);
    if(!pass){
      assert.equal(page.events[0].source,"critical_archive");
      assert.deepEqual(page.history_gap,{from:1,to:12,count:12,critical_lost_through:6,
        recovered_critical_count:1,reason:"ring_overwritten"});
      assert.equal(page.buffer_backpressure,true);
    }
    assert(page.continue_from_cursor>flow.confirmed);
    got.push(...page.events.map(e=>e.event_cursor));
    flow.acknowledge(page.continue_from_cursor,flow.revision);
  }
  assert.equal(flow.pending,false);
  assert.equal(flow.confirmed,780);
  assert.deepEqual(got.toSorted((a,b)=>a-b),[11,...Array.from({length:768},(_,i)=>13+i)]);
  const diag=flow.diagnostics(780);
  assert.equal(diag.buffer_event_bytes,0);
  assert.equal(diag.critical_lost_through,6);
  assert(diag.peak_backlog_records<=768);
});

test("century: disconnection freezes writes and a recovery scan leaves the unread order at the original cursor",async t=>{
  let down=true;
  const seen=new Set();
  const request=async(name,a)=>{
    assert.notEqual(a.changesState,true);
    seen.add(name);
    if(down)throw new PipeError("pipe_connection_lost","sample interruption");
    switch(name){
      case "get_session":case "get_status":return frame(1);
      case "get_research_control_state":return frame(1,{areas:Object.fromEntries(
        ["physics","society","engineering"].map(k=>[k,{control_mode:"native"}]))});
      case "get_economy":case "get_colonies":return frame(1,{resources:[],colonies:[],colonies_readable:true,
        page:{offset:0,total_entries:0,next_offset:null}});
      case "get_fleets":return frame(1,{offset:0,next_offset:null,fleets:[],colonization_orders:[],
        colony_ship_orders:[],terminal_orders:[]});
      case "get_construction_control_state":return frame(1,{mode:"native",colonies_readable:true,planets:[]});
      case "get_control_state":return frame(1,{mode:"native",bound:true,empire_name:"C",managed_actions:[]});
      case "get_species":return frame(1,{founder_species:{species_id:0}});
      case "wait_for_update":return frame(1,{events:a.parameters.event_cursor===0?
        [event(1,"construction_completed",1,{operation_id:"build-interrupted"})]:[]});
      default:throw Error("Unexpected recovery call "+name);
    }
  };
  const lite=runtime(request);
  t.after(()=>lite.close());
  lite.observed(frame(0));
  const disconnected=await lite.wait(query(),signal);
  assert.equal(disconnected.status,"temporarily_disconnected");
  assert.equal(disconnected.data.writes_allowed,false);
  assert.throws(()=>lite.authorize(frame(1),"set_research",args,lite.version),e=>e.status==="resync_required");
  down=false;
  const recovered=await lite.session(signal,{request});
  assert.equal(recovered.data.resync?.complete,true,JSON.stringify(recovered.data.resync));
  assert.deepEqual(recovered.data.resync.journal,{through:1,collected:1,pending:false,confirmed:0,unread:true});
  for(const method of ["get_control_state","get_research_control_state","get_construction_control_state","get_fleets"])
    assert(seen.has(method));
  const r=await lite.wait({...query(),until_game_date:date(2)},signal);
  assert.equal(r.data.events[0].operation_id,"build-interrupted");
  assert.equal(lite.diagnostics(frame(1)).confirmed_cursor,0);
});

test("century: changed sovereignty, a human takeover and a reload invalidate original authority",async t=>{
  const c=new Continuity(scratch(t));
  const first=frame(0);
  c.accept("observe_empire",first);
  c.beginSegment(who.session_id,who.player_id);
  const old=c.soloStart(who.session_id,who.player_id).wait_token;
  let sample=first;
  const lite=runtime(async()=>sample);
  t.after(()=>lite.close());
  for(const replacement of [
    {...frame(1),country_id:1},
    frame(1,{is_human_controlled:true}),
    frame(1,{session_generation:"2"})
  ]){
    lite.observed(first);
    const epoch=lite.version;
    lite.authorize(first,"queue_construction",args,epoch);
    sample=replacement;
    const wake=await lite.wait(query(),signal);
    assert.equal(wake.status,"session_changed");
    assert.equal(wake.data.requires_confirmation,true);
    assert.equal(wake.data.writes_allowed,false);
    assert.deepEqual(wake.data.events,[]);
    assert.throws(()=>lite.authorize(first,"queue_construction",args,epoch),e=>e.status==="session_changed");
  }
  c.disconnect();
  const later=frame(0,{session_generation:"2"});
  c.accept("get_session",later);
  assert.equal(c.ready,false);
  const denied=await c.wait(query(),async()=>assert.fail("old cursor must not reach the pipe"));
  assert.equal(denied.status,"resync_required");
  c.accept("observe_empire",later);
  assert.equal(c.resolveWaitToken(old),undefined);
  assert.equal(c.requestStop(who.session_id,who.player_id,"foreign-release"),undefined);
});

test("century: failed resource sampling cannot consume a notification or fire a false decision",async t=>{
  let fail=true,polls=0;
  const lite=runtime(async(method,a)=>{
    if(method==="wait_for_update"){
      polls++;
      return frame(1,{events:a.parameters.event_cursor===0?[event(1,"strategic_heartbeat",1)]:[]});
    }
    assert.equal(method,"get_economy");
    if(fail)throw new PipeError("request_timeout","sample unavailable");
    return frame(1,{population:201});
  });
  t.after(()=>lite.close());
  lite.observed(frame(0));
  const input={...query(),until_game_date:date(2),watch:{thresholds:[{field:"population",op:"gte",value:200}]}};
  const timeout=await lite.wait(input,signal);
  assert.equal(timeout.data.read_status,"request_timeout");
  assert.equal(timeout.data.event_cursor,0);
  assert.deepEqual(timeout.data.watch.matches,[]);
  assert.equal(timeout.data.watch.unavailable[0].reason,"not_sampled");
  fail=false;
  const recovered=await lite.wait(input,signal);
  assert.equal(polls,2);
  assert.equal(recovered.data.events[0].event_cursor,1);
  assert.deepEqual(recovered.data.watch.matches,[{threshold:0,value:201}]);
  verifyWake(recovered.data,true,1);
  // Negative controls exercise the same decision predicate used in all 1200
  // boundaries. Neither a missing wake nor a missing threshold can pass it.
  for(const bad of [{wake_reason:"timeout"},{watch:{matches:[]}}])
    assert.throws(()=>verifyWake({...recovered.data,...bad},true,1),assert.AssertionError);
});

test("century: stop suppresses a continuation and retains the original handback through restart",async t=>{
  const dir=scratch(t),ledger=new Continuity(dir);
  ledger.accept("observe_empire",frame(0));
  ledger.beginSegment(who.session_id,who.player_id);
  const input=ledger.soloStart(who.session_id,who.player_id);
  let nativeReads=0;
  const listener=listeners(async(method,a)=>{
    assert.equal(method,"wait_for_update");
    assert.equal(a.changesState,false);
    nativeReads++;
    return frame(1,{events:[event(1,"research_slot_idle",1,{area:"physics"})]});
  },ledger);
  t.after(()=>listener.lite.close());
  listener.lite.observed(frame(0));
  const first=await listener.call("wait_for_update",input);
  assert.equal(first.data.events[0].event,"research_slot_idle");
  const release=ledger.requestStop(who.session_id,who.player_id,"release-first");
  assert.equal(release.id,"release-first");
  assert.equal(ledger.requestStop(who.session_id,who.player_id,"release-second").id,release.id);
  const replay=await listener.call("wait_for_update",input);
  assert.equal(replay.data.response_retry,true);
  assert.equal(replay.data.writes_allowed,false);
  assert.equal(replay.data.next_wait,undefined);
  assert.equal(replay.data.stop_requested.operation_id,release.id);
  const stopped=await listener.call("wait_for_update",first.data.next_wait);
  assert.equal(stopped.data.wake_reason,"stop_requested");
  assert.equal(stopped.data.next_wait,undefined);
  assert.equal(nativeReads,1);
  assert.equal(ledger.markHandback(who.session_id,who.player_id,release.id,false),true);
  const reopened=new Continuity(dir);
  const live=frame(1);
  reopened.accept("get_session",live);
  assert.equal(live.data.stop_requested.operation_id,release.id);
  assert.equal(live.data.stop_requested.readback_required,true);
  assert.equal(live.data.next_wait,undefined);
  assert.equal(reopened.markHandback(who.session_id,who.player_id,"release-second",true),false);
  assert.equal(reopened.handback(who.session_id,who.player_id).confirmed,false);
});
