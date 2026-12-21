import type { CallToolResult } from "@modelcontextprotocol/sdk/types.js";
import { isDeepStrictEqual } from "node:util";
import { z } from "zod";
import type { Spec } from "./model-layer.js";
import { readScope } from "./player-view.js";

type Row=Record<string,unknown>;
type Context={signal:AbortSignal};
type Handler=(args:Row,ctx:Context)=>Promise<CallToolResult>;
type Entry={handler:Handler;spec:Spec};
type Lookup={method:string;name:string;params:{limit:number}};
type Inspect=(actor:Row,queries:Lookup[],ctx:Context)=>Promise<CallToolResult>;
type Result=(v:Row)=>CallToolResult;
type Known={method:string;intent:Row;ids:Row};
const record=(v:unknown):v is Row=>!!v&&typeof v==="object"&&!Array.isArray(v);
const names=["fleet_name","target_system_name","target_country_name","planet_name"] as const;
type Alias=typeof names[number];
const directions=["order_fleet_move","order_survey","order_build_outpost","order_build_special_expansion"];
const fleets=[...directions,"order_colonization","order_military_action"];
const colonies=["queue_construction","recruit_army"];
const contacts=["propose_diplomatic_action","declare_war","offer_peace"];
const label=z.string().trim().min(1).max(256).regex(/^[^\x00-\x1F\x7F]+$/u).optional();
const idFor={fleet_name:"fleet_id",target_system_name:"target_system_id",target_country_name:"target_country_id",planet_name:"planet_id"};
const keyFor={fleet_name:"fleet_id",target_system_name:"system_id",target_country_name:"country_id",planet_name:"planet_id"};
const from={fleet_name:"get_fleets",target_system_name:"get_star_systems",target_country_name:"get_diplomacy",planet_name:"get_colonies"};
function aliases(method:string):Alias[]{
  if(colonies.includes(method))return ["planet_name"];
  if(contacts.includes(method))return ["target_country_name"];
  if(directions.includes(method))return ["fleet_name","target_system_name"];
  return fleets.includes(method)?["fleet_name"]:[];
}
export function resolveHints(method:string){
  const fields=aliases(method);
  if(!fields.length)return {};
  const first=fields[0];
  return {name_substitution:{required_one:[idFor[first],first],requires_operation_id:true,
    ...(fields.length>1?{when_system_required:["target_system_id","target_system_name"]}:{}),
    ...(colonies.includes(method)||contacts.includes(method)?{name_scope:"singleplayer"}:{}),
    inspect:fields.map(name=>({method:from[name],name,read_id:keyFor[name],order_id_field:idFor[name]}))}};
}
const lookup=(method:string,name:string):Lookup=>({method,name,params:{limit:24}});
const asActor=(args:Row)=>Object.fromEntries(["session_id","player_id","country_id","p0"].filter(k=>args[k]!==undefined).map(k=>[k,args[k]]));
const finiteId=(x:unknown)=>typeof x==="number"&&Number.isSafeInteger(x)&&x>=0&&x<0xffffffff;
const reference="Use an exact displayed name instead of the corresponding ID. Requires operation_id. Ambiguity never sends an order.";

// Bindings and the authoritative operation ledger are always re-read. This
// map only recognizes repeated parameters within one MCP process. Losing it
// cannot allow execution of another command under an existing operation ID.
export class PlayerOrders {
  private readonly known=new Map<string,Known>();
  private readonly inFlight=new Map<string,{method:string;intent:Row}>();
  constructor(private entries:Map<string,Entry>,private inspect:Inspect,private result:Result){}
  wrap(method:string,entry:Entry):Entry{
    const allowed=aliases(method);
    if(!allowed.length)return entry;
    const {handler,spec}=entry;
    const original=spec.inputSchema;
    const shape=original.shape;
    const extra:z.ZodRawShape={};
    const solo=colonies.includes(method)||contacts.includes(method);
    for(const name of allowed){
      extra[idFor[name]]=shape[idFor[name]].optional();
      extra[name]=label.describe((solo?"SP only. ":"")+reference+" Exact name from "+from[name]+".");
    }
    const inputSchema=original.extend(extra);
    const call:Handler=async(args,ctx)=>{
      const parse=(a:Row)=>{
        const strict=original.safeParse(a);
        if(!strict.success)return this.result({status:"invalid_request",data:{reason:"required_order_fields",submitted:false,
          fields:strict.error.issues.slice(0,5).map(i=>i.path)}});
        return handler(strict.data,ctx);
      };
      if(!names.some(k=>args[k]!==undefined))return parse(args);
      const actor=asActor(args),op=args.operation_id;
      const reject=(reason:string,extra:Row={})=>this.result({status:"invalid_request",data:{reason,operation_id:op,submitted:false,...extra}});
      if(typeof op!=="string")return reject("named_order_requires_operation_id");
      if(solo&&(args.p0===true||typeof args.player_id!=="string"||!args.player_id.startsWith("observer-")))
        return reject("explicit_target_id_required_for_paired_order");
      for(const k of names)if(args[k]!==undefined&&args[idFor[k]]!==undefined)
        return reject("choose_id_or_name",{fields:[k,idFor[k]]});
      const key=JSON.stringify([args.session_id,args.player_id,op]);
      const running=this.inFlight.get(key);
      if(running)return this.result({status:"pending",data:{operation_id:op,do_not_retry:true,readback_required:true,
        reason:running.method===method&&isDeepStrictEqual(running.intent,args)?"named_order_in_progress":"operation_id_conflict"}});
      this.inFlight.set(key,{method,intent:args});
      try{
        const ledger=this.entries.get("get_control_state")!;
        const parsed=ledger.spec.inputSchema.safeParse({...actor,operation_id:op});
        if(!parsed.success)return reject("invalid_receipt_query");
        const state=(await ledger.handler(parsed.data,ctx)).structuredContent;
        const data=state?.data;
        const previous=this.known.get(key);
        const unclear=(reason:string,info:Row={})=>this.result({status:"unavailable_action",data:{
          operation_id:op,do_not_retry:true,readback_required:true,reason,...info}});
        if(!state||state.status!=="ok"||state.session_id!==actor.session_id||state.player_id!==actor.player_id||
            !finiteId(state.country_id)||actor.country_id!==undefined&&state.country_id!==actor.country_id||
            !record(data)||!Array.isArray(data.operations)||data.operations.length!==data.operation_count)
          return unclear("original_order_query_incomplete");
        if(data.operation_count!==0){
          const receipt=data.operations[0];
          if(!record(receipt)||receipt.operation_id!==op)return unclear("original_order_query_incomplete");
          const conflict=receipt.method!==method||previous&&(previous.method!==method||!isDeepStrictEqual(previous.intent,args));
          return this.result({...state,...(conflict?{status:"invalid_request"}:{}),data:{...data,
            reason:conflict?"operation_id_conflict":previous?"original_order_readback":"original_order_name_unverified",
            readback_only:true,do_not_retry:true,original_name_verified:!!previous&&!conflict}});
        }
        if(previous)return unclear("prior_order_not_visible");
        const keys=names.filter(k=>typeof args[k]==="string");
        const queries=keys.map(k=>lookup(from[k],String(args[k])));
        const scanned=(await this.inspect(actor,queries,ctx)).structuredContent;
        if(!scanned||scanned.status!=="ok"||!record(scanned.data)||!Array.isArray(scanned.data.replies))
          return reject("name_lookup_unavailable",{inspect:queries,detail:record(scanned?.data)?scanned.data.reason:undefined});
        const replies=scanned.data.replies;
        const scope=readScope(state);
        const strict={...args},ids:Row={};
        for(const [i,k] of keys.entries()){
          const answer=replies[i],field=idFor[k];
          if(!record(answer)||answer.resolution!=="unique"||!record(answer.unique_target)||!finiteId(answer.unique_target[keyFor[k]]))
            return reject("name_choice_required",{field:k,candidates:replies,inspect:queries,
              hint:"只采用完整且唯一的可见名称。按候选的完整 ID 消除重名，查不全时用 inspect 和 resume_name 续查。"});
          if(answer.country_id!==scope.country||answer.session_generation!==scope.generation||answer.build_id!==scope.build||
            answer.world_id!==scope.world||answer.control_version!==scope.control||
            i>0&&answer.revision!==replies[0].revision)return reject("collection_changed_restart",{inspect:queries});
          ids[field]=strict[field]=answer.unique_target[keyFor[k]];
          delete strict[k];
        }
        const checked=original.safeParse(strict);
        if(!checked.success||ctx.signal.aborted)return reject(ctx.signal.aborted?"cancelled":"required_order_fields",
          checked.success?{}:{fields:checked.error.issues.slice(0,5).map(i=>i.path)});
        if(this.known.size>=256)this.known.delete(this.known.keys().next().value!);
        this.known.set(key,{method,intent:structuredClone(args),ids});
        const response=await handler(checked.data,ctx);
        const v=response.structuredContent;
        if(!v||!record(v.data))return response;
        if(v.data.submitted===false&&v.status==="invalid_request"&&v.data.operation_phase===undefined&&!v.data.do_not_retry)this.known.delete(key);
        const value={...v,data:{...v.data,resolved_targets:ids}};
        return {...response,structuredContent:value,content:[{type:"text" as const,text:JSON.stringify(value)}]};
      }finally{this.inFlight.delete(key);}
    };
    return {spec:{...spec,inputSchema,description:spec.description+" "+reference},handler:call};
  }
}
