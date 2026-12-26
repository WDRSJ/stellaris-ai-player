// Contract recording is deliberately separate from verification. A normal
// build never overwrites a baseline. Run with an unpacked 1.7.0 release.
import {isolated,profile,summary} from "./packaged-client.mjs";
import {world,take,control,session,district,release,scope} from "./game-boundary.mjs";
import assert from "node:assert/strict";
import {writeFileSync,readFileSync,readdirSync,statSync} from "node:fs";
import {resolve,join} from "node:path";
import {pathToFileURL} from "node:url";
const json=p=>JSON.parse(readFileSync(p,"utf8").replace(/^\uFEFF/,""));

function shape(schema){
  if(Array.isArray(schema))return schema.map(shape);
  if(!schema||typeof schema!=="object")return schema;
  return Object.fromEntries(Object.entries(schema).filter(([k])=>!["description","title","$schema","examples"].includes(k)).map(([k,v])=>[k,shape(v)]));
}
function discovery(c){
  return Object.fromEntries([...c.tools].sort(([a],[b])=>a<b?-1:1).map(([name,t])=>[name,{
    read:t.annotations?.readOnlyHint,...shape(t.inputSchema)}]));
}
export function encode(modes){
  const pool=[],index=new Map();
  function intern(s){
    const v=JSON.stringify(s);
    if(index.has(v))return index.get(v);
    index.set(v,pool.length);pool.push(s);return pool.length-1;
  }
  const catalog={};
  for(const [mode,table] of Object.entries(modes)){
    catalog[mode]=Object.fromEntries(Object.entries(table).map(([name,{properties,...schema}])=>[
      name,intern({...schema,properties:Object.fromEntries(Object.entries(properties??{}).map(([k,v])=>[k,intern(v)]))})]));
  }
  return {catalog,pool};
}
export function decode({catalog,pool}){
  return Object.fromEntries(Object.entries(catalog).map(([mode,table])=>[mode,
    Object.fromEntries(Object.entries(table).map(([name,i])=>[name,{...pool[i],properties:
      Object.fromEntries(Object.entries(pool[i].properties).map(([k,j])=>[k,pool[j]]))}]))]));
}
function size(path){
  return readdirSync(path,{withFileTypes:true}).reduce((n,file)=>{
    const p=join(path,file.name);
    return n+(file.isDirectory()?size(p):/\.(db|sqlite)(-wal|-shm)?$/.test(p)?statSync(p).size:0);
  },0);
}
export async function measure(plugin,folder,benchmark=true){
  const dataset={build:json(join(plugin,"unified.json")).build_id,host:profile(),samples:{},
    protocol:json(join(plugin,"mcp-server/protocol.json")),launch:readdirSync(plugin).filter(f=>/\.(cmd|mjs)$/.test(f)).sort()};
  const schemas={};
  for(const mode of ["compact","full"])await isolated(plugin,folder,async ctx=>{
    const state=world(ctx);
    const c=await ctx.start(mode);
    dataset.runtime=ctx.node;
    assert(c.tools.has("ai_player_host_session"));
    schemas[mode]=discovery(c);
    const result=dataset.samples[mode]={tools:c.tools.size,list_bytes:c.list.bytes};
    if(!benchmark){await c.close();return;}
    await take(c);
    const queued=await c.call("queue_construction",district);
    assert.equal(queued.status,"ok",JSON.stringify(queued).slice(0,300));
    assert.equal(state.stock,1500);
    const first=await control(c,{operation_id:district.operation_id});
    assert.equal(first.data.operations?.[0]?.queue_item_id,101,JSON.stringify(first).slice(0,520));
    const fixed=async i=>{
      const snap=await session(c);
      assert.equal(snap.country_id,0);
      assert.equal(snap.data.goal_next?.stop_action?.mode,"native");
      const current=await control(c,{operation_id:district.operation_id});
      assert.equal(current.data.operations[0].operation_id,district.operation_id);
      assert.equal(current.data.operations[0].queue_item_id,101);
      const options=mode==="compact"?await c.call("research",{...scope,op:"cards"}):await c.call("get_research",scope);
      assert.deepEqual(options.data.areas.physics.candidates,[]);
      const identity=mode==="compact"?await c.call("control",{...scope,op:"identity"}):await c.call("get_identity",scope);
      assert.equal(identity.data.empire_name,"恒星联盟");
    };
    for(let i=0;i<6;i++)await fixed(i);
    c.calls.splice(0);
    for(let i=0;i<60;i++)await fixed(i);
    Object.assign(result,{cycles:60,requests:c.calls.length,bytes:summary(c.calls.map(t=>t.bytes)),latency_ms:summary(c.calls.map(t=>t.ms)),
      native:c.calls.reduce((n,t)=>n+t.native,0),peak_working_set:c.peak(),database:size(ctx.base)});
    assert(result.peak_working_set>0);
    assert.equal(state.writes.length,1);
    await release(c);assert.equal(state.active,false);assert.equal(state.bound,false);
    await c.close();
  });
  return {...dataset,...encode(schemas)};
}
if(process.argv[1]&&import.meta.url===pathToFileURL(process.argv[1]).href){
  const [source,target]=process.argv.slice(2);
  const data=await measure(resolve(source),resolve(target,".."));
  writeFileSync(target,JSON.stringify(data)+"\n",{flag:"wx"});
  console.log(JSON.stringify(data.samples));
}
