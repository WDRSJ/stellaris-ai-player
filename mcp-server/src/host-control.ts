// Local recovery for a stopped or disconnected model. The same public
// MCP methods and native writer checks apply. No auto-acquisition here.
import {randomUUID} from "node:crypto";
import {Client} from "@modelcontextprotocol/sdk/client/index.js";
import {StdioClientTransport} from "@modelcontextprotocol/sdk/client/stdio.js";
import {fileURLToPath} from "node:url";
import {createInterface} from "node:readline/promises";
import {buildId} from "./protocol.js";

type Row=Record<string,unknown>;
const obj=(x:unknown):Row=>x&&typeof x==="object"&&!Array.isArray(x)?x as Row:{};
const marked=(x:unknown)=>typeof x==="string"&&x.length>0;
type Query=(name:string,args:Row)=>Promise<Row>;
function binding(s:Row){
  const d=obj(s.data),p=obj(d.p0),next=obj(d.goal_next),a=obj(next.stop_action);
  if(s.status!=="ok"||!marked(s.session_id)||d.build_id!==buildId||a.session_id!==s.session_id)return;
  if(d.is_multiplayer===true){
    if(next.stop_tool!=="ai_player_release_construction_control"||a.p0!==true||a.scope!=="full_strategy"||
      p.role!=="host"||p.owner_verified!==true||p.members_verified!==true||p.world_verified!==true||p.ai_verified!==true||
      p.player_id!==a.player_id||p.country_id!==a.country_id||!marked(p.world_id)||
      p.world_id!==a.expected_world_id||p.control_version!==a.expected_control_version||!marked(p.hold_operation_id))return;
    return {country:p.country_id,mp:true,key:[s.session_id,p.player_id,p.country_id,p.world_id,p.hold_operation_id,p.control_version],a,p,
      lookup:next.next_tool==="ai_player_get_control_state"&&a.operation_id===p.release_operation_id&&marked(a.operation_id)};
  }
  const strategy=obj(obj(d.control_readback).full_strategy??d.full_strategy);
  if(d.is_multiplayer!==false||d.is_human_controlled!==false||!marked(s.player_id)||s.player_id!==a.player_id||
     strategy.country_id!==s.country_id||!Number.isSafeInteger(s.country_id)||d.writes_allowed!==true||
     !["ai_player_set_empire_control_mode","ai_player_get_control_state"].includes(String(next.stop_tool)))return;
  return {country:s.country_id,mp:false,key:[s.session_id,s.player_id,s.country_id,d.session_generation,
    strategy.solo_control_version],a,p,lookup:next.stop_tool==="ai_player_get_control_state"&&marked(a.operation_id)};
}
export async function localControl(call:Query,confirm:(summary:Row)=>Promise<boolean>){
  const current=()=>call("ai_player_get_session",{});
  const first=await current(),data=obj(first.data),next=obj(data.goal_next),p=obj(data.p0);
  const who=binding(first);
  const summary={status:first.status,country_id:who?.country??p.country_id??first.country_id,mode:data.mode,
    role:p.role,control:next.state??obj(data.control_readback).mode,available:!!who,
    original:p.release_operation_id??obj(data.stop_requested).operation_id};
  if(!who||(!who.lookup&&!await confirm(summary)))return summary;
  const second=binding(await current());
  if(!second||JSON.stringify(second.key)!==JSON.stringify(who.key))
    return {...summary,status:"session_changed",submitted:false};
  const {a,mp}=second;
  const id=a.operation_id??("stop-"+randomUUID());
  const action=mp?{...a,operation_id:id}:{session_id:a.session_id,player_id:a.player_id,operation_id:id,mode:"native"};
  // Calling release with the original ID makes the production dispatcher
  // inspect any already-sent release instead of issuing a second command.
  if(who.lookup&&!second.lookup)return {...summary,status:"session_changed",submitted:false};
  const answer=second.lookup?await call("ai_player_get_control_state",{
    session_id:a.session_id,player_id:a.player_id,operation_id:id,...(mp?{p0:true,country_id:who.country}:{})}):
    await call(mp?"ai_player_release_construction_control":"ai_player_set_empire_control_mode",action);
  const r=obj(answer.data),state=obj(r.p0),order=obj(r.operation);
  const cleared=(mask:unknown)=>obj(mask).research===false&&obj(mask).construction===false;
  const confirmed=mp?state.world_id===second.p.world_id&&state.release_confirmed===true&&
    state.release_operation_id===id&&order.operation_id===id&&order.release_confirmed===true&&
    order.readback_confirmed===true&&order.operation_phase==="completed"&&Number(state.release_turn)>0&&
    order.release_turn===state.release_turn&&state.released_turn===state.release_turn&&
    state.peer_released_turn===state.release_turn&&cleared(state.local_hold)&&cleared(state.domain_hold):
    answer.session_id===a.session_id&&answer.player_id===a.player_id&&answer.country_id===who.country&&
    r.operation_id===id&&obj(r.release_readback).confirmed===true;
  return {...summary,status:answer.status,operation_id:id,confirmed,turn:state.released_turn,peer_turn:state.peer_released_turn};
}

export async function hostMain(){
  const client=new Client({name:"ai-player-host-recovery",version:"1"});
  const transport=new StdioClientTransport({command:process.execPath,args:[fileURLToPath(new URL("./index.js",import.meta.url))],
    env:{...Object.fromEntries(Object.entries(process.env).filter((p):p is [string,string]=>p[1]!==undefined)),
      STELLARIS_AI_TOOL_MODE:"full"}});
  try{
    await client.connect(transport);
    const result=await localControl(async(name,args)=>{
      const answer=await client.callTool({name,arguments:args});
      return obj(answer.structuredContent);
    },async summary=>{
      if(process.argv[2]!=="--interactive")return false;
      console.log(JSON.stringify(summary));
      const rl=createInterface({input:process.stdin,output:process.stdout});
      try{return (await rl.question("交还该帝国给原生 AI？输入 Y 交还，回车仅查看。 Release to native AI [y/N] ")).trim().toUpperCase()==="Y";}
      finally{rl.close();}
    });
    console.log(JSON.stringify(result));
    if("confirmed" in result)console.log(result.confirmed?"已确认交还。 Handback confirmed.":
      "未确认。保持原局，联机双方在线继续走时，再查原单。 Unconfirmed. Keep the same game running and check the original order.");
    else if(!result.available)console.log("没有可核实的完整授权或当前写连接不可用。 No verified full-control session or writer unavailable.");
  }finally{await client.close();}
}
