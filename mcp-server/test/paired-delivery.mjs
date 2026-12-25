// Exercise the package's private archive reader against a fresh local tree.
// No game, production plugin directory, DSH profile or MCP call is involved.
import assert from "node:assert/strict";
import test from "node:test";
import {mkdir,mkdtemp,readFile,writeFile} from "node:fs/promises";
import {tmpdir} from "node:os";
import {join} from "node:path";
import {pathToFileURL} from "node:url";

const source=await readFile(new URL("../P0.mjs",import.meta.url),"utf8");
const build=/const build="([^"]+)"/.exec(source)[1];
const root=await mkdtemp(join(tmpdir(),"stellaris-projection-"));
const module=join(root,"mcp-server","P0.mjs");
const dir=join(root,"logs","paired");
await mkdir(dir,{recursive:true});
await mkdir(join(root,"mcp-server"));
await writeFile(module,source+"\nexport {delivery};\n");
const {delivery}=await import(pathToFileURL(module).href);
const run="s"+"6".repeat(32),world=run+".3",name=run+"-Host-v2";
const actors={a:0,b:1,c:9},tail=11;
const boundary={control_version:2,hold_operation_id:"op.hold",effective_turn:4,release_turn:9,tail_turn:tail};
function files(){
  const receipt={run,version:2,country_id:9,step:9,hold:"op.hold",release:"op.release",mask:0};
  const common={build,control_version:2,control_released:true,release_confirmed:true};
  const control={...common,receipt,delivery_scope:"steam_control_only",sealed_delivery:false};
  const frame=host=>({build,run,version:2,host,ids:[0,1,9],members:[1,2],epoch:host?3:1,seal:false,
    boot:host?"h":"p",echo:host?"p":"h",beat:12,echo_beat:8,hold:"op.hold",release:"op.release",mask:0,
    boundary:{scope:"full_strategy",phase:5,effective_turn:4,applied_turn:4,release_turn:9,released_turn:9,
      tail_turn:tail,witness:[5,7,8,9,0,1,2,3,4,5,9]}});
  const proof={...control,host:frame(true),peer:frame(false),origin:"Host",world_id:world};
  const peer={...proof,origin:"Peer",world_id:run+".1"};
  const scope="steam_numbered_projection";
  const window={complete:true,gaps:0,offered:2,tail_turn:tail,rows:[1,2].map(capture_seq=>
    ({capture_seq,stage:"tick",state:{note:"按 UTF-8 字节计数"},monotonic_ms:100+capture_seq}))};
  const localWindow={...proof,window,delivery_scope:scope},peerWindow={...peer,window,delivery_scope:scope};
  const transfer=doc=>{
    const bytes=Buffer.byteLength(JSON.stringify(doc));
    return {scope:doc===peer?"peer_release_archive_only":"peer_numbered_projection",
      saved_or_acknowledged:true,pending_save:false,conflict:false,offset:bytes,bytes};
  };
  const peer_window=transfer(peerWindow);
  const numbered_delivery={delivery_scope:scope,tail_turn:tail,peer_window,local_rows:2,
    sealed_delivery:true,local_window_saved:true,local_window_complete:true,report_saved:true};
  const status={...control,run,host:true,world_id:world,control_archive_saved:true,peer_receipt_archived:true,
    peer_receipt_received:true,tail_confirmed:true,local:frame(true),remote:frame(false),archive_transfer:transfer(peer),
    numbered_delivery};
  const report={...common,receipt,host:true,run,delivery_report:true,delivery_scope:scope,sealed_delivery:true,
    local_rows:2,tail_turn:tail,local_proof:name+".json",local_projection:name+"-tail.json",
    peer_archive:name+"-peer.json",peer_projection:name+"-peer-tail.json",peer_receipt:name+"-ack.json",peer_window};
  const ack={...control,host:true,run,peer_receipt_received:true,paired_proof:name+".json"};
  return Object.fromEntries(Object.entries({"":proof,"-ack":ack,"-peer":peer,"-tail":localWindow,
    "-peer-tail":peerWindow,"-report":report,status}).map(([key,v])=>[key,structuredClone(v)]));
}
async function runCase(change=()=>{}){
  const docs=files();
  change(docs);
  for(const [key,value] of Object.entries(docs)){
    const filename=(key==="status"?run+"-Host":name+key)+".json";
    await writeFile(join(dir,filename),JSON.stringify(value));
  }
  return delivery(world,actors,"op.release",boundary,0,new AbortController().signal);
}
test("full numbered record requires all files within the current binding",async()=>{
  const result=await runCase();
  assert.equal(result.state,"sealed_and_received");
  assert.equal(result.delivery_scope,"steam_numbered_projection");
  assert.equal(result.sealed_delivery,true);
  assert.equal(result.full_exchange_capture,false);
  assert.equal(result.received,2);
});
test("legacy paired control remains a separate handback",async()=>{
  const result=await runCase(d=>delete d.status.numbered_delivery);
  assert.equal(result.state,"paired_control_sealed_delivery_unverified");
  assert.equal(result.sealed_delivery,false);
});
test("incomplete transfer retains the release for original-id polling",async()=>{
  const result=await runCase(d=>Object.assign(d.status.numbered_delivery,{report_saved:false,sealed_delivery:false}));
  assert.equal(result.terminal,false);
  assert.equal(result.control_released,true);
  assert.equal(result.sealed_delivery,false);
});
for(const [label,mutate] of Object.entries({
  "stale host version":d=>d["-report"].control_version=4,
  "stale peer epoch":d=>d["-peer"].peer.epoch=2,
  "mismatched actor":d=>d["-peer-tail"].peer.ids[2]=8,
  "mismatched membership":d=>d["-peer"].host.members[0]=3,
  "both witness rows changed":d=>{for(const k of ["host","peer"])d["-tail"][k].boundary.witness[1]=5;},
  "unconfirmed ACK":d=>d["-ack"].peer_receipt_received=false,
  "conflicting live remote":d=>d.status.numbered_delivery.peer_window.conflict=true,
  "short projection":d=>d["-report"].peer_window.bytes--,
  "noncontiguous peer sequence":d=>d["-peer-tail"].window.rows[0].capture_seq=2,
  "wrong tail":d=>d["-tail"].window.tail_turn=10,
  "missing projection data":d=>d["-tail"]=null,
  "unrelated peer projection path":d=>d["-report"].peer_projection="../other.json",
  "host OOS":d=>d.status.synchronization={write_blocked:true},
  "known gap":d=>d["-tail"].window.gaps=1,
  "current local version changed":d=>d.status.control_version=4
}))test(label,async()=>{
  const result=await runCase(mutate);
  assert.equal(result.control_released,true);
  assert.equal(result.sealed_delivery,false);
  assert.notEqual(result.state,"sealed_and_received");
});
