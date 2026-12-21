// Host-only recipe. Every call goes back through the registered tool validator,
// Runtime Lite and the normal pipe. No direct IPC, player mutation or retry.
import {readFile} from "node:fs/promises";
import {setTimeout as wait} from "node:timers/promises";
const build="M5.6-p0-20261221.10";
const id=x=>Number.isSafeInteger(x)&&x>=0&&x<0xffffffff;
const areas=["physics","society","engineering"];
const channels=["construction","research"];
const strategy="full_strategy";
const automaticWorld=/^(s[a-f0-9]{32})\.[0-9]+$/;
const assert=(v,why)=>{if(!v)throw new Error(why)};
const accepted=new Set(["pending","submitted","ok","completed"]);
const uncertain=new Set(["outcome_unknown","timeout","request_timeout","pipe_connection_lost","cancelled"]);
const terminal=r=>["completed","failed","rejected","cancelled","expired"].includes(r?.operation_phase);
const raw=n=>Number.isSafeInteger(n)||(typeof n==="string"&&/^-?\d{1,20}$/.test(n));
const usableKey=k=>typeof k==="string"&&k.length>0&&!k.includes("\0")&&Buffer.byteLength(k)<=256;
const turn=n=>Number.isSafeInteger(n)&&n>0;
// A busy card's normal availability describes the current occupied slot.
// Only the native, independent replacement verdict can qualify a different card.
export function evaluateResearch(page,replace){
  const slots={};
  let replacement,idle,positive;
  for(const area of areas){
    const s=page.areas?.[area],current=s?.current;
    const slot=slots[area]={state:s?.slot_state??"unknown",queued_items:s?.queued_items??null,
      current:current?.key??null};
    const cards=s?.candidates??[];
    if(s?.slot_state==="idle"&&s.queued_items===0&&current==null){
      const card=cards.find(c=>c.availability===true&&usableKey(c.key));
      if(card)idle??={area,tech_key:card.key,replace_current:false};
      else slot.reason="no_legal_idle_card";
    }else if(current?.special_project===true||["queued_behind_project","special_project"].includes(s?.slot_state)){
      slot.reason="special_project_queue";
    }else if(s?.slot_state!=="researching"||s.queued_items!==1||current?.slot!==0||
             current.special_project!==false||!usableKey(current.key)){
      slot.reason=s?.replacement_reason??(s?.queued_items>1?"multiple_queue_items":"ordinary_slot_unverified");
    }else if(!replace){
      slot.reason="replacement_not_authorized";
    }else{
      const card=cards.find(c=>c.replacement_eligible===true&&usableKey(c.key)&&c.key!==current.key);
      if(card){
        const choice={area,tech_key:card.key,expected_current_tech_key:current.key,replace_current:true,cancel_confirm:true};
        if(raw(current.progress_raw)&&BigInt(current.progress_raw)>0n)positive??=choice;
        replacement??=choice;
        slot.progress_raw=current.progress_raw;
      }
      else slot.reason=s.replacement_reason??cards.find(c=>c.key!==current.key&&c.replacement_reason)?.replacement_reason??
        "no_legal_replacement_candidate";
    }
  }
  return {slots,replacement:positive??replacement,idle};
}
// The Steam control receipt and the numbered delivery are separate files.
// Only examine the current Host run and version. No path comes from a report.
async function steamProjection({summary,status,proof,name,key,version,boundary,pair,receipt,signal}){
  const scope="steam_numbered_projection",tail=boundary.tail_turn,live=status.numbered_delivery;
  const base={...summary,delivery_scope:scope,paired_control_sealed:true,tail_turn:tail,
    sealed_delivery:false,full_exchange_capture:false};
  const fail=reason=>({...base,state:"paired_projection_unverified",terminal:true,reason,
    hint:"已确认交还。编号投影证据缺失或冲突，请保留原单与两端日志，勿重复交还。"});
  if(live?.delivery_scope!==scope||!turn(version)||version%2||proof.origin!=="Host"||
     status.synchronization?.write_blocked===true||proof.synchronization?.write_blocked===true)
    return fail("projection_scope_or_sync_conflict");
  if(live.peer_window?.conflict===true||status.archive_transfer?.conflict===true)
    return fail("projection_conflict");
  if(live.local_window_saved===true&&(live.local_window_complete!==true||live.tail_turn!==tail))
    return fail("local_window_incomplete");
  if(!live.report_saved&&!live.sealed_delivery)
    return {...base,state:"paired_projection_pending",terminal:false,
      local_rows:live.local_rows,peer_bytes:live.peer_window?.offset,expected_bytes:live.peer_window?.bytes,
      hint:"交还已确认，正等待编号投影保存和回传。仅按原号续查。"};
  const complete=t=>t?.saved_or_acknowledged===true&&t.conflict===false&&t.pending_save===false&&
    turn(t.bytes)&&t.bytes<=8*1024*1024&&t.offset===t.bytes;
  if(live.sealed_delivery!==true||live.report_saved!==true||live.tail_turn!==tail||
     live.local_window_saved!==true||live.local_window_complete!==true||!turn(live.local_rows)||
     !complete(live.peer_window)||!complete(status.archive_transfer))return fail("live_transfer_incomplete");
  const read=async(suffix,size)=>{
    const bytes=await readFile(new URL("../logs/paired/"+name+suffix+".json",import.meta.url),{signal});
    if(bytes.length>8*1024*1024||(size!==undefined&&size!==bytes.length))throw Error("byte_count_mismatch");
    return JSON.parse(bytes.toString("utf8"));
  };
  const identity=d=>d?.build===build&&d.control_version===version&&receipt(d.receipt)&&
    d.control_released===true&&d.release_confirmed===true;
  const same=(a,b)=>JSON.stringify(a)===JSON.stringify(b);
  const binding=d=>pair(d.host,d.peer)&&["host","peer"].every(k=>{
    const frame=d[k],prior=proof[k];
    return frame.boot===prior.boot&&frame.epoch===prior.epoch&&frame.seal===false&&
      turn(frame.beat)&&turn(frame.echo_beat)&&same(frame.members,prior.members)&&
      same(frame.boundary.witness,prior.boundary.witness);
  });
  try{
    const report=await read("-report");
    if(!identity(report)||report.host!==true||report.run!==key||report.delivery_report!==true||
       report.delivery_scope!==scope||report.sealed_delivery!==true||report.tail_turn!==tail||
       report.local_rows!==live.local_rows||!complete(report.peer_window)||
       report.peer_window.bytes!==live.peer_window.bytes||report.peer_window.scope!=="peer_numbered_projection"||
       report.local_proof!==name+".json"||report.local_projection!==name+"-tail.json"||
       report.peer_archive!==name+"-peer.json"||report.peer_projection!==name+"-peer-tail.json"||
       report.peer_receipt!==name+"-ack.json")return fail("projection_report_mismatch");
    if(!binding({host:status.local,peer:status.remote})||!binding(proof))
      return fail("projection_binding_mismatch");
    const peer=await read("-peer",status.archive_transfer.bytes);
    if(!identity(peer)||!binding(peer)||peer.origin!=="Peer"||peer.delivery_scope!=="steam_control_only"||
       peer.world_id!==key+"."+proof.peer.epoch||peer.synchronization?.write_blocked===true)
      return fail("peer_receipt_mismatch");
    const counts=[];
    for(const role of ["Host","Peer"]){
      const doc=role==="Host"?await read("-tail"):await read("-peer-tail",report.peer_window.bytes);
      const w=doc?.window;
      if(!identity(doc)||!binding(doc)||doc.origin!==role||doc.delivery_scope!==scope||
         doc.world_id!==key+"."+proof[role.toLowerCase()].epoch||
         doc.host.boundary.tail_turn!==tail||doc.peer.boundary.tail_turn!==tail||
         w?.tail_turn!==tail||w.complete!==true||w.gaps!==0||!turn(w.offered)||w.offered>8192||
         !Array.isArray(w.rows)||w.rows.length!==w.offered||role==="Host"&&w.offered!==report.local_rows||
         !w.rows.every((row,i)=>row?.capture_seq===i+1&&usableKey(row.stage)&&turn(row.monotonic_ms)&&
           row.state&&typeof row.state==="object"&&!Array.isArray(row.state)))return fail("projection_window_mismatch");
      counts.push(w.offered);
    }
    return {...base,state:"sealed_and_received",terminal:true,transport_complete:true,
      sealed_delivery:true,local:counts[0],received:counts[1],remote_advertised:counts[1],
      hint:"双端交还和本次 Steam 编号投影已逐项核实。完整 Exchange 诊断另计。"};
  }catch(e){
    if(signal?.aborted)return {...base,state:"paired_snapshot_pending",terminal:false};
    return fail(e?.message==="byte_count_mismatch"?"projection_byte_count_mismatch":"projection_evidence_unavailable");
  }
}

// Only the installed Host can locate the exchange report. Check the original
// game, run and complete transfer independently of the two control masks.
async function delivery(world,actors,operation,boundary,deadline,signal){
  const read=async path=>JSON.parse((await readFile(new URL(path,import.meta.url),"utf8")).replace(/^\uFEFF/u,""));
  // The automatic transport has no standalone Exchange invocation or
  // per-user role file. Its two envelopes are separate from heavy capture
  // delivery. Never authorize a command from this historical material.
  const steam=automaticWorld.exec(world);
  if(steam){
    const key=steam[1],file="../logs/paired/"+key+"-Host";
    const version=boundary.control_version,name=key+"-Host-v"+version;
    if(!turn(version)||version%2||!turn(boundary.effective_turn)||!turn(boundary.release_turn))
      return {state:"paired_boundary_invalid",sealed_delivery:false,terminal:true};
    const scope=r=>r?.build===build&&r.control_version===version&&r.delivery_scope==="steam_control_only"&&
      r.sealed_delivery===false;
    const receipt=r=>r?.version===version&&r.run===key&&r.country_id===actors.c&&r.hold===boundary.hold_operation_id&&
      r.release===operation&&r.mask===0&&r.step===boundary.release_turn;
    const pair=(host,peer)=>[host,peer].every((x,i)=>x?.build===build&&x.host===(i===0)&&x.run===key&&
      x.mask===0&&x.release===operation&&x.version===version&&x.hold===boundary.hold_operation_id&&
      x.ids?.length===3&&x.ids[0]===actors.a&&x.ids[1]===actors.b&&x.ids[2]===actors.c&&
      x.boundary?.scope===strategy&&x.boundary.phase===5&&x.boundary.effective_turn===boundary.effective_turn&&
      x.boundary.applied_turn===boundary.effective_turn&&x.boundary.release_turn===boundary.release_turn&&
      x.boundary.released_turn===boundary.release_turn&&boundary.release_turn>boundary.effective_turn&&
      Array.isArray(x.boundary.witness)&&x.boundary.witness.length===11&&x.boundary.witness[10]===boundary.release_turn&&
      Array.isArray(x.members)&&x.members.length===2&&x.members.every(id)&&x.members[0]!==x.members[1]&&
      turn(x.epoch)&&usableKey(x.boot))&&key+"."+host.epoch===world&&host.boot===peer.echo&&peer.boot===host.echo&&
      JSON.stringify(host.members)===JSON.stringify(peer.members)&&
      JSON.stringify(host.boundary.witness)===JSON.stringify(peer.boundary.witness);
    // A release checkpoint precedes the post-release window. It cannot prove
    // the tail or the peer's durable receipt. Verify each publication separately.
    let summary={run:key,transport:"SteamNetworkingMessages002",delivery_scope:"steam_control_only",
      control_archive_saved:false,peer_receipt_archived:false,sealed_delivery:false};
    for(let i=0;i<7&&!signal?.aborted;i++){
      try{
        const proof=await read(file+"-v"+version+".json");
        if(scope(proof)&&proof.world_id===world&&proof.control_released===true&&proof.release_confirmed===true&&
           receipt(proof.receipt)&&pair(proof.host,proof.peer)){
          summary.control_archive_saved=true;
          summary.control_released=true;
          const ack=await read(file+"-v"+version+"-ack.json");
          if(scope(ack)&&ack.run===key&&ack.host===true&&receipt(ack.receipt)&&ack.peer_receipt_received===true&&
             ack.paired_proof===name+".json"){
            summary.peer_receipt_archived=true;
            const status=await read(file+".json");
            if(scope(status)&&status.run===key&&status.host===true&&status.world_id===world&&
               status.control_released===true&&status.release_confirmed===true&&status.control_archive_saved===true&&
               status.peer_receipt_archived===true&&status.peer_receipt_received===true&&status.tail_confirmed===true&&
               pair(status.local,status.remote)&&status.local.boot===proof.host.boot&&status.remote.boot===proof.peer.boot&&
               [status.local,status.remote].every(x=>x.seal===false&&x.boundary.tail_turn===boundary.tail_turn)&&
               turn(boundary.tail_turn)&&boundary.tail_turn>=boundary.release_turn+2){
              if(status.numbered_delivery!==undefined){
                const verified=await steamProjection({summary,status,proof,name,key,version,boundary,pair,receipt,signal});
                if(verified.terminal||i===6||performance.now()+350>=deadline||signal?.aborted)return verified;
              }else return {...summary,state:"paired_control_sealed_delivery_unverified",terminal:true,
                paired_control_sealed:true,tail_turn:boundary.tail_turn,
                hint:"双端交还及确认回执已保存，未使用 Exchange 诊断回传。"};
            }
          }
        }
      }catch{/* proof, peer ack and status are published independently */}
      if(performance.now()+350>=deadline)break;
      await wait(300);
    }
    return {...summary,state:"paired_snapshot_pending"};
  }
  let run;
  try{run=await read("../m56-run.json")}catch{return {state:"report_unavailable",terminal:true}}
  const key=run?.test_run_id;
  if(typeof key!=="string"||!/^[a-zA-Z0-9_-]{1,48}$/.test(key)||!world.startsWith(key+".")||
     run.build!==build||run.scenario_id!=="P0"||run.role!=="Host"||
     !["a","b","c"].every(k=>run[k]===actors[k]))return {state:"run_changed",terminal:true};
  const folder="../../../M56-evidence/"+key+"/Host/";
  let summary={run:key,sealed_delivery:false};
  for(let i=0;i<4&&!signal?.aborted;i++){
    try{
      const r=await read(folder+"report.json");
      if(!Object.keys(run).every(k=>r.run?.[k]===run[k])||r.offline!==false)return {state:"report_scope_changed",terminal:true};
      summary={...summary,local:r.local_segments,received:r.received,remote_advertised:r.remote_advertised,
        local_capture_status:r.local_capture_status,remote_capture_status:r.remote_capture_status,
        transport_complete:r.transport_complete,control_released:r.control_released,
        first_error:r.first_error,errors:r.errors,drain:r.drain};
      if(r.sealed_delivery===true&&r.transport_complete===true&&r.control_released===true&&
         r.local_capture_status==="complete"&&r.remote_capture_status==="complete"&&
         r.received===r.remote_advertised&&r.received>0&&r.local_segments>0){
        const frames=await Promise.all(["p0-local","p0-remote"].map(n=>read(folder+n+".json")));
        if(frames.every((x,i)=>x.build===build&&x.host===(i===0)&&x.run===key&&x.seal===true&&
           x.mask===0&&x.release===operation&&x.version>0&&x.version===frames[0].version&&
           x.ids?.[0]===actors.a&&x.ids[1]===actors.b&&x.ids[2]===actors.c&&
           x.version===boundary.control_version&&x.hold===boundary.hold_operation_id&&
           x.boundary?.scope===strategy&&x.boundary.effective_turn===boundary.effective_turn&&
           x.boundary.applied_turn===boundary.effective_turn&&x.boundary.release_turn===boundary.release_turn&&
           x.boundary.released_turn===boundary.release_turn&&
           x.boundary.tail_turn===boundary.tail_turn&&turn(boundary.tail_turn)&&boundary.tail_turn>=boundary.release_turn+2))
          return {...summary,state:"sealed_and_received",sealed_delivery:true,tail_turn:boundary.tail_turn};
      }
      if(["timed_out","incomplete"].includes(r.drain))return {...summary,state:"delivery_incomplete",terminal:true};
    }catch{/* the exchange can still be creating the final report */}
    if(performance.now()+300>=deadline)break;
    await wait(250);
  }
  return {...summary,state:"delivery_unconfirmed"};
}
export async function runP0({call,session_id,player_id,country_id,operation_id,resume_only=false,signal,
  initial_session,qualification_probes=1,replace=false,sent=[],requireBusy=false,scan}){
  const start=performance.now(),deadline=start+6550;
  const trace=[];
  const note=(stage,fields={})=>{
    trace.push({stage,elapsed_ms:Math.round(performance.now()-start),...fields});
    if(trace.length>18)trace.shift();
  };
  const out={build_id:build,operation_id,country_id,mode:"multiplayer",experiment:"p0",mp_supported:false,
    scope:strategy,replacement_authorized:replace,automatic_resubmission:false,orders:{},release:"not_requested",
    seal:"not_requested",resume_only,qualification_probes,tail_confirmed:false,trace};
  const op=k=>operation_id+"."+k;
  const base={p0:true,country_id};
  const control={...base,confirm:true,planet_id:"all",domains:channels,scope:strategy};
  let world,owned=false,paused=false,waiting;
  const pauseHint=()=>paused?"游戏已暂停，请玩家确认后推进共同回合。":"若游戏已暂停，请玩家确认后推进共同回合。";
  function check(r,paired=false){
    const d=r?.data;
    assert(r?.session_id===session_id&&d?.build_id===build,"session_or_build_changed");
    if(typeof d.is_paused==="boolean")paused=d.is_paused;
    if(paired){
      assert(r.status==="ok"&&r.player_id==="paired-read-"+session_id&&r.country_id===country_id&&
        d.experiment==="paired_read"&&d.writes_allowed===false,"paired_read_unavailable");
      return d;
    }
    const p=d.p0;
    assert(p?.role==="host"&&p.country_id===country_id&&p.player_id===player_id&&p.owner_verified&&
      p.world_verified&&p.members_verified&&p.ai_verified&&p.world_id&&(!world||p.world_id===world)&&
      id(p.a)&&id(p.b)&&p.c===country_id&&new Set([p.a,p.b,p.c]).size===3&&
      (!out.roster||(p.a===out.roster.a&&p.b===out.roster.b)),"world_or_controller_changed");
    world=p.world_id;
    return p;
  }
  async function query(key){
    let r;
    for(let attempt=0;attempt<3;attempt++){
      r=await call("get_control_state",{...base,operation_id:op(key)});
      if(!["pipe_connection_lost","pipe_not_available","pipe_connect_failed","pipe_connect_timeout","request_timeout"].includes(r?.status)||attempt===2)break;
      await wait(1100);
    }
    const p=check(r);
    assert(r.status==="ok"&&r.data.operation_id===op(key),"operation_readback_unavailable");
    const receipt=r.data.operations?.find(x=>x.operation_id===op(key))??r.data.operation;
    if(receipt)assert(receipt.operation_id===op(key)&&receipt.method===({hold:"set_construction_mode",
      tech:"set_research",build:"queue_construction",release:"release_construction_control"})[key],"wrong_order_identity");
    out.last_control={control_version:p.control_version,current_turn:p.current_turn,hold_confirmed:p.hold_confirmed,
      applied_turn:p.applied_turn,peer_applied_turn:p.peer_applied_turn,reason:p.reason,waiting_for:p.waiting_for,
      connection_verified:p.connection_verified,last_ack_ms:p.last_ack_ms,echo_ms:p.echo_ms};
    const last=trace.at(-1);
    if(last?.stage!==key+"_query"||last?.phase!==receipt?.operation_phase||last?.waiting_for!==p.waiting_for)
      note(key+"_query",{phase:receipt?.operation_phase,waiting_for:p.waiting_for,request_id:r.request_id});
    assert(receipt||!out.orders[key],"original_order_unavailable");
    if(receipt){
      const previous=out.orders[key];
      assert(!previous||(previous.method===receipt.method&&previous.country_id===receipt.country_id&&
        previous.control_version===receipt.control_version&&
        ["cancel_stage","selection_stage"].every(stage=>previous[stage]?.sequence==null||
          previous[stage].sequence===receipt[stage]?.sequence)&&
        (!previous.execution_verified||previous.sequence===receipt.sequence)),"original_order_changed");
      out.orders[key]=receipt;
      if(["tech","build"].includes(key))out[key+"_readback"]="original_id_confirmed";
    }
    return {p,receipt};
  }
  async function poll(key,done,ms,cleanup=false){
    const until=Math.min(deadline,performance.now()+ms);
    do{
      signal?.throwIfAborted();
      const x=await query(key);
      if(done(x))return x;
      if(["failed","rejected","cancelled","expired"].includes(x.receipt?.operation_phase))return x;
      if(performance.now()+200>=until||paused&&x.p.waiting_for==="simulation_advance"||
         !cleanup&&x.p.connection_verified===false)break;
      await wait(175,undefined,{signal});
    }while(performance.now()<until);
    out.hint=pauseHint()+"按原号查询，勿补单。";
  }
  async function quote(method,params={}){
    signal?.throwIfAborted();
    if(performance.now()>=deadline)throw Error("resume_quote_page");
    const answer=await call(method,{...params,player_id:"paired-read-"+session_id});
    note(method,{request_id:answer.request_id,status:answer.status,revision:answer.revision});
    return check(answer,true);
  }
  async function selectBuild(){
    // Only the page location is resumable. Read each selected planet
    // again, so a vanished colony or a changed queue never reuses a quote.
    let cursor=scan?.stage==="build"?scan:undefined;
    let offset=cursor?.offset??0;
    for(;;){
      out.quote_cursor={stage:"build",offset,...cursor};
      const planets=await quote("get_planets",{offset,limit:20});
      assert(Array.isArray(planets.planets),"planet_page_unavailable");
      const index=cursor?planets.planets.findIndex(p=>p.planet_id===cursor.planet_id):0;
      for(const planet of planets.planets.slice(Math.max(0,index))){
        if(!id(planet.planet_id)||!id(planet.construction_queue_id)||
           (planet.carrier_type==="ship"&&(!id(planet.carrier_id)||!id(planet.colony_id))))continue;
        let from=planet.planet_id===cursor?.planet_id?cursor.option_offset??0:0;
        for(;;){
          out.quote_cursor={stage:"build",offset,planet_id:planet.planet_id,option_offset:from};
          const r=await quote("get_planet_build_options",{planet_id:planet.planet_id,buildable_only:true,offset:from,limit:10});
          assert(Array.isArray(r.options),"construction_page_unavailable");
          if(r.queue_id!==undefined&&r.queue_id!==planet.construction_queue_id)break;
          if(["carrier_type","carrier_id","colony_id"].some(k=>
              (planet.carrier_type==="ship"||r[k]!==undefined)&&r[k]!==planet[k]))break;
          const x=r.options.find(v=>(v.planet_id??r.planet_id)===planet.planet_id&&v.can_build===true&&
            v.cost_complete===true&&v.queued===false&&!v.reserved_by_order&&usableKey(v.construction_key)&&
            (v.construction_type==="district"||v.construction_type==="building"&&id(v.zone_id)));
          if(x){
            delete out.quote_cursor;
            out.quoted_queue_id=planet.construction_queue_id;
            out.quoted_colony={planet_id:planet.planet_id,colony_id:planet.colony_id,carrier_id:planet.carrier_id,
              carrier_type:planet.carrier_type,planet_class:planet.planet_class};
            out.quoted_cost=x.effective_cost;
            return {planet_id:planet.planet_id,construction_type:x.construction_type,construction_key:x.construction_key,
              ...(x.construction_type==="building"?{zone_id:x.zone_id}:{})};
          }
          if(!id(r.next_offset)||r.next_offset<=from)break;
          from=r.next_offset;
        }
      }
      const next=planets.next_offset??planets.page?.next_offset;
      if(!id(next)||next<=offset)break;
      offset=next;
      cursor=undefined;
    }
    delete out.quote_cursor;
    return null;
  }
  async function selectTech(){
    const cursor=scan?.stage==="tech"?scan:undefined;
    let offset=cursor?.offset??0,idleOffset=cursor?.idle_offset;
    const scanDeadline=Math.min(deadline,performance.now()+5000);
    for(;;){
      out.quote_cursor={stage:"tech",offset,idle_offset:idleOffset};
      const r=await quote("get_research",{offset,limit:20});
      const {slots,replacement,idle}=evaluateResearch(r,replace);
      out.research_slots=slots;
      if(replacement)return replacement;
      if(idle&&!requireBusy){
        idleOffset??=offset;
        if(!replace||!areas.some(a=>slots[a].state==="researching")||!id(r.next_offset))return idle;
      }
      if(!id(r.next_offset)||r.next_offset<=offset)break;
      out.quote_cursor={stage:"tech",offset:r.next_offset,idle_offset:idleOffset};
      if(performance.now()>=scanDeadline){
        out.cancellation_attempted=false;
        out.tech_result="research_candidate_scan_incomplete";
        return null;
      }
      offset=r.next_offset;
    }
    if(idleOffset!==undefined){
      // The idle option may have come from an earlier page. Re-read it
      // after checking for any eligible busy slot on the following pages.
      const first=evaluateResearch(await quote("get_research",{offset:idleOffset,limit:20}),replace);
      out.research_slots=first.slots;
      if(first.replacement||first.idle)return first.replacement??first.idle;
    }
    out.cancellation_attempted=false;
    const reasons=areas.map(area=>out.research_slots[area].reason);
    out.tech_result=reasons.every(r=>r===reasons[0])&&reasons[0]||"no_legal_research_option";
    return null;
  }
  const stage=r=>r?.execution_verified===true&&r.host_executed===true&&r.peer_executed===true&&
    r.readback_confirmed===true&&id(r.source)&&id(r.sequence)&&r.sequence>0;
  const original=(r,key,method)=>stage(r)&&r.operation_id===op(key)&&r.method===method&&r.country_id===country_id&&
    r.operation_phase==="completed"&&r.control_version===out.orders.hold?.control_version;
  const points=s=>[s.saved_raw,s.queued_raw,s.progress_raw,s.stored_raw].every(raw)&&
    BigInt(s.saved_raw)+BigInt(s.queued_raw)===BigInt(s.progress_raw);
  function verifyTech(){
    const t=out.orders.tech,c=t?.cancel_stage,s=t?.selection_stage;
    const replacement=!!(c||s||out.tech_option?.replace_current);
    if(replacement){
      out.replacement_verified=replace&&stage(c)&&stage(s)&&c.source===s.source&&c.sequence!==s.sequence&&
        c.operation_id===op("tech")&&s.operation_id===op("tech")&&s.sequence===t.sequence&&s.source===t.source&&
        c.country_id===country_id&&s.country_id===country_id&&c.slot===0&&s.slot===0&&
        c.cancellation_confirmed===true&&c.points_preserved===true&&points(c)&&c.saved_after_raw===c.progress_raw&&
        c.stored_after_raw===c.stored_raw&&c.before_count===1&&c.after_count===0&&
        s.before_count===0&&s.after_count===1&&s.selection_confirmed===true&&s.points_preserved===true&&points(s)&&
        raw(s.saved_before_raw)&&BigInt(s.progress_raw)>=BigInt(s.saved_before_raw)&&s.stored_before_raw===s.stored_raw&&
        ["saved_raw","progress_raw","stored_raw"].every(k=>t[k]===s[k])&&
        c.tech_key!==s.tech_key&&s.tech_key===t.tech_key&&c.area===s.area&&s.area===t.area&&
        (!out.tech_option||c.tech_key===out.tech_option.expected_current_tech_key);
      if(t?.partial_execution){out.partial_execution=true;out.tech_result=t.reason??"replacement_incomplete";}
    }
    out.tech_verified=original(t,"tech","set_research")&&t.selection_confirmed===true&&t.slot===0&&
      (!replacement||out.replacement_verified===true)&&!t.partial_execution&&
      areas.includes(t.area)&&usableKey(t.tech_key)&&[t.progress_raw,t.saved_raw,t.stored_raw].every(raw)&&
      (!out.tech_option||(t.area===out.tech_option.area&&t.tech_key===out.tech_option.tech_key));
    if(!out.tech_verified&&t?.execution_verified)out.tech_result="research_slot_or_points_unconfirmed";
    return out.tech_verified;
  }
  function verifyBuild(){
    const b=out.orders.build,t=out.orders.tech;
    out.build_verified=original(b,"build","queue_construction")&&id(b.queue_id)&&id(b.queue_item_id)&&
      b.charge_confirmed===true&&b.charge_count===1&&!!b.charge_raw&&Object.keys(b.charge_raw).length>0&&
      b.source===t?.source&&b.sequence!==t.sequence&&b.sequence!==t.cancel_stage?.sequence&&
      (!out.build_option||(b.queue_id===out.quoted_queue_id&&b.planet_id===out.build_option.planet_id&&
        (out.quoted_colony?.colony_id===undefined||b.colony_id===out.quoted_colony.colony_id)&&
        (out.quoted_colony?.carrier_id===undefined||b.carrier_id===out.quoted_colony.carrier_id)&&
        (out.quoted_colony?.carrier_type!=="ship"||b.ship_id===out.quoted_colony.carrier_id)&&
        b.construction_type===out.build_option.construction_type&&b.construction_key===out.build_option.construction_key&&
        (b.construction_type!=="building"||b.zone_id===out.build_option.zone_id)));
    if(!out.build_verified&&b?.execution_verified)out.build_result="queue_or_single_charge_unconfirmed";
    return out.build_verified;
  }
  const active=p=>p.hold_operation_id===op("hold")&&!p.release_operation_id&&p.authorized&&
    p.connection_verified&&p.control_version>0&&p.hold_confirmed===true&&p.scope===strategy&&
    p.strategy_ready===true&&p.local_ready&&p.peer_ready&&turn(p.effective_turn)&&
    p.applied_turn===p.effective_turn&&p.peer_applied_turn===p.effective_turn&&
    channels.every(d=>p.domain_hold?.[d]&&p.local_hold?.[d]&&p.hooks?.[d]);
  let initialVersion=0;
  const known=key=>sent.includes(key)||!!out.orders[key];
  async function submit(key,method,params){
    assert(!known(key),"query_original_operation");
    signal?.throwIfAborted();
    waiting=key;
    if(resume_only){out.resume_only=false;out.continued=true;}
    const r=await call(method,{...base,...params,confirm:true,operation_id:op(key),
      expected_control_version:key==="hold"?initialVersion:out.hold.version});
    const reason=r.data?.reason??r.status;
    out[key+"_submission"]={status:r.status,reason:r.data?.reason,request_id:r.request_id};
    note(key+"_submission",out[key+"_submission"]);
    if(uncertain.has(r.status))await query(key);
    else if(!accepted.has(r.status)){
      const preflight=r.data?.submitted===false&&r.status==="unavailable_action";
      const allowResume=preflight&&["common_hold_unconfirmed","paired_turn_or_connection_unverified",
        "stale_control_version","control_scope_or_strategy_unconfirmed","connection_expired",
        "query_original_operation","p0_preflight_failed"].includes(reason);
      if(!allowResume)waiting=undefined;
      out[key+"_submission"].phase=r.data?.submitted===false?"not_submitted":"rejected";
      out[key+"_result"]=r.data?.reason??r.status;
      if(key==="hold")out.reason=out.hold_result;
      return false;
    }
    return true;
  }
  async function confirmBusiness(key){
    waiting=key;
    const done=await poll(key,({receipt,p})=>terminal(receipt)||!active(p),12500);
    const receipt=out.orders[key];
    if(!terminal(receipt)){
      out[key+"_result"]=receipt?.reason??"execution_unconfirmed_query_only";
      if(key==="tech"&&receipt?.cancel_stage?.execution_verified){
        out.tech_result=receipt.execution_stage==="selection_submitted"?"selection_unconfirmed":"waiting_for_next_turn";
      }
      return false;
    }
    if(!done||!active(done.p)||done.p.control_version!==out.hold.version){
      out[key+"_result"]="control_recheck_required";
      return false;
    }
    waiting=undefined;
    if(!receipt.execution_verified)out[key+"_result"]=receipt.reason??"execution_unconfirmed_query_only";
    return !!done&&active(done.p)&&done.p.control_version===out.hold.version&&
      (key==="tech"?verifyTech():verifyBuild());
  }
  async function runOrders(){
    const p=check(initial_session??await call("get_session",{}));
    out.roster={a:p.a,b:p.b,c:p.c};out.world_id=world;
    if(resume_only){
      // The server matched this invocation against the saved authorization.
      // A saved send with no receipt is still a send, never a fresh order.
      for(const key of ["hold","tech","build","release"])await query(key);
      assert(out.orders.hold?.operation_id===op("hold"),"hold_receipt_unknown");
      owned=p.hold_operation_id===op("hold");
      if(known("release")||p.release_operation_id){
        if(p.release_operation_id&&p.release_operation_id!==op("release"))throw Error("different_release_order");
        return;
      }
      assert(owned,"hold_not_confirmed_query_original");
      if(known("build")&&!known("tech"))throw new Error("research_original_missing");
    }else{
      initialVersion=p.control_version;
      assert(((!p.hold_operation_id&&initialVersion===0)||p.can_reacquire===true)&&p.full_strategy?.experiment_eligible===true&&p.connection_verified&&
        channels.every(d=>p.hooks?.[d]===true),"not_available_for_new_run");
      if(!await submit("hold","set_construction_mode",{...control,mode:"manual_hold",confirmed_roster:out.roster}))return;
    }
    waiting="hold";
    const a=await poll("hold",({p,receipt})=>active(p)&&receipt?.hold_confirmed===true&&receipt.scope===strategy&&
      p.effective_turn===receipt.effective_turn&&receipt.control_version===p.control_version,9000);
    if(!a?.receipt?.hold_confirmed){
      out.reason="full_strategy_hold_unconfirmed";
      if(a?.receipt&&terminal(a.receipt)&&a.receipt.operation_phase!=="completed")waiting=undefined;
      return;
    }
    owned=true;
    waiting=undefined;
    out.hold={version:a.p.control_version,domains:a.p.domain_hold,scope:a.p.scope,
      strategy_ready:a.p.strategy_ready,effective_turn:a.p.effective_turn,applied_turn:a.p.applied_turn,
      peer_applied_turn:a.p.peer_applied_turn,local_ready:a.p.local_ready,peer_ready:a.p.peer_ready};
    if(!known("tech")){
      waiting="tech_quote";
      out.tech_option=await selectTech();
      if(!out.tech_option){
        if(out.tech_result!=="research_candidate_scan_incomplete")waiting=undefined;
        return;
      }
      delete out.quote_cursor;
      if(!await submit("tech","set_research",out.tech_option))return;
    }
    if(!await confirmBusiness("tech")){
      out.build_result="research_not_confirmed";
      return;
    }
    if(!known("build")){
      waiting="build_quote";
      out.build_option=await selectBuild();
      if(!out.build_option){waiting=undefined;out.build_result="no_legal_planet_option_found";return;}
      if(!await submit("build","queue_construction",out.build_option))return;
    }
    if(!await confirmBusiness("build"))return;
    // Reconcile both original IDs after the charge has appeared on both
    // machines. A control query never enters a write path.
    waiting="readback";
    for(const key of ["tech","build"]){
      const {p}=await query(key);
      assert(active(p)&&p.control_version===out.hold.version,"control_changed_before_readback");
    }
    assert(verifyTech()&&verifyBuild(),"original_readback_unconfirmed");
    out.originals_rechecked=true;
    waiting=undefined;
  }
  async function handback(){
    // Automatic lobby transport keeps a per-control archive. Closing
    // the legacy Exchange stream here would prohibit a later approved Hold.
    const automatic=automaticWorld.test(world);
    out.release="unconfirmed";
    const {p}=await query("hold");
    assert(p.hold_operation_id===op("hold"),"hold_owner_changed");
    if(p.release_operation_id&&p.release_operation_id!==op("release"))throw Error("different_release_order");
    if(!p.release_operation_id&&!known("release")){
      signal?.throwIfAborted();
      const r=await call("release_construction_control",{...control,operation_id:op("release"),seal_after_release:!automatic,
        expected_control_version:p.control_version});
      out.release_submission={status:r.status,reason:r.data?.reason};
      if(!accepted.has(r.status)&&!uncertain.has(r.status))throw new Error(r.data?.reason??r.status);
    }
    const released=({p,receipt})=>p.release_confirmed===true&&receipt?.release_confirmed===true&&
      p.release_operation_id===op("release")&&p.scope===strategy&&p.hold_operation_id===op("hold")&&
      turn(p.release_turn)&&p.release_turn>p.effective_turn&&p.release_turn===p.released_turn&&
      p.release_turn===p.peer_released_turn&&p.release_turn===receipt.release_turn&&
      p.control_version===receipt.control_version&&
      channels.every(d=>p.domain_hold?.[d]===false&&p.local_hold?.[d]===false);
    const r=await poll("release",released,9000,true);
    if(!r||!released(r))return;
    out.release="confirmed";
    out.release_turn=r.p.release_turn;
    out.release_version=r.p.control_version;
    out.interceptions={host:r.p.interceptions,peer:r.p.peer_interceptions};
    out.interception_effect=Object.values(out.interceptions).some(v=>v&&Object.values(v).some(n=>typeof n==="number"&&n>0))?"observed":"本轮未观察到";
    // A frozen release receipt is proof of handback only. The later native
    // observation comes from current control state and both sealed packets.
    out.seal="pending_post_release_window";
    const observed=x=>released(x)&&x.p.tail_confirmed===true&&x.p.seal_requested===!automatic&&
      turn(x.p.tail_turn)&&x.p.tail_turn>=out.release_turn+2;
    const tail=observed(r)?r:await poll("release",observed,9000,true);
    if(!tail||!observed(tail)){
      out.hint="双端已交还，尚未确认后续两个共同模拟回合。"+pauseHint()+"按原号续查，勿重复交还。";
      return;
    }
    out.tail_confirmed=true;
    out.tail_turn=tail.p.tail_turn;
    out.seal=automatic?"checking_control_archive":"requested_verify_exchange_report";
    if(automatic)out.can_reacquire=tail.p.can_reacquire===true;
  }
  try{await runOrders();}
  catch(e){
    out.reason=e?.message??"interrupted";
    if(!waiting&&sent.length)waiting="reconcile";
  }
  if(signal?.aborted){
    out.reason="caller_cancelled_or_slice_deadline";
    waiting??="reconcile";
  }
  if(waiting){
    out.release="pending_original_order";
    out.pending_stage=waiting;
    out.hint=pauseHint()+"未叫停时由原 Goal 立即用同前缀 next_action 续办。只读查询不会推进。已送达或不明的原单禁止重发。";
  }else if(owned){
    try{await handback();}
    catch(e){out.release_error=e?.message??"release_unconfirmed";}
  }
  if(out.release==="confirmed"&&out.tail_confirmed){
    out.delivery=await delivery(world,out.roster,op("release"),{...out.orders.release,
      hold_operation_id:op("hold"),tail_turn:out.tail_turn},deadline,signal);
    out.seal=out.delivery.state;
  }
  verifyTech();
  verifyBuild();
  out.elapsed_ms=Math.round(performance.now()-start);
  out.stages=Object.fromEntries(["hold","tech","build","release"].map(k=>{
    const receipt=out.orders[k];
    const submission=out[k+"_submission"];
    return [k,receipt?.partial_execution?"partial":receipt?.operation_phase??
      (sent.includes(k)||submission&&submission.phase===undefined?"outcome_unknown":submission?.phase??"not_submitted")];
  }));
  const complete=out.orders.hold?.hold_confirmed&&out.build_verified&&out.tech_verified&&
    out.release==="confirmed"&&out.tail_confirmed&&out.seal==="sealed_and_received";
  return {status:complete&&!out.reason?"ok":"partial",session_id,player_id,country_id,data:out};
}

