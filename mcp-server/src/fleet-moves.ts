import { setTimeout as delay } from "node:timers/promises";
import { isDeepStrictEqual } from "node:util";
import type { CallToolResult } from "@modelcontextprotocol/sdk/types.js";
import { z } from "zod";
import { objectId } from "./protocol.js";
import type { Spec } from "./model-layer.js";
import type { PlayerReadContext } from "./player-tools.js";
import { readScope } from "./player-view.js";

type Row=Record<string,unknown>;
type Entry={spec:Spec;handler:(args:Row,ctx:PlayerReadContext)=>Promise<CallToolResult>};
const object=(v:unknown):v is Row=>!!v&&typeof v==="object"&&!Array.isArray(v);
const valid=(v:unknown):v is number=>typeof v==="number"&&Number.isSafeInteger(v)&&v>=0&&v<0xffffffff;
const pick=(r:Row,...keys:string[])=>Object.fromEntries(keys.filter(k=>r[k]!==undefined).map(k=>[k,r[k]]));
const failed=(r:Row)=>["failed","rejected","outcome_unknown","cancelled","interrupted","expired"].includes(String(r.operation_phase));
const ids=z.array(objectId).min(1).max(32).optional();
const methodName="order_fleet_move";

// CSendFleetToLocationCommand carries exactly one fleet. Each child keeps
// its normal game-side operation and queue proof. An ambiguous answer
// stops the series and subsequent calls with those IDs only read receipts.
export class FleetMoves {
  private active=new Set<string>();
  private seen=new Map<string,Row>();
  constructor(private entries:Map<string,Entry>,private result:(v:Row)=>CallToolResult){}
  wrap(method:string,entry:Entry):Entry{
    const read=method==="get_control_state";
    if(!read&&method!==methodName)return entry;
    const {handler,spec}=entry;
    const inputSchema=read?spec.inputSchema.extend({
      move_fleet_ids:ids.describe("Read the original move receipts in the same fleet order with the first operation_id.")
    }):spec.inputSchema.extend({
      fleet_ids:ids.describe("Move these unique owned fleets to target_system_id. Optional fleet_id must be first. Use one operation_id up to 57 characters. Each fleet has an independent queue.")
    });
    const description=spec.description+(read?" Read a move group with operation_id and move_fleet_ids.":
      " For a group use fleet_ids and one target_system_id. This issues independent moves, stopping on missing queue evidence. Subsequent IDs end in .move02, .move03 and so on.");
    return {spec:{...spec,inputSchema,description},handler:async(input,ctx)=>{
      const args={...input},field=read?"move_fleet_ids":"fleet_ids";
      const fleets=args[field];
      delete args[field];
      if(fleets===undefined)return handler(args,ctx);
      const id=args.operation_id;
      const reject=(reason:string)=>this.result({status:"invalid_request",data:{reason,submitted:false,operation_id:id}});
      if(!Array.isArray(fleets)||!fleets.length||fleets.length>32||!fleets.every(valid)||
        new Set(fleets).size!==fleets.length||args.fleet_id!==undefined&&args.fleet_id!==fleets[0])
        return reject("ordered_unique_fleet_ids_required");
      if(!read&&(!valid(args.target_system_id)||args.replace_current===true&&args.append_queue===true||
         ["action","native_order_id","ship_id","fleet_name","target_system_name","planet_id","bypass_id","destination_bypass_id","commit"]
           .some(k=>args[k]!==undefined)))return reject("move_group_requires_ordinary_system_move");
      if(typeof id!=="string"||!/^[A-Za-z0-9_.-]{1,57}$/.test(id))return reject("move_group_requires_one_id_up_to_57_characters");
      const actor=pick(args,"session_id","player_id","p0","country_id");
      if(read&&Object.keys(args).some(k=>k!=="operation_id"&&!Object.hasOwn(actor,k)))return reject("choose_one_receipt_view");
      const paired=actor.p0===true;
      if(!actor.session_id||!actor.player_id||paired&&!valid(actor.country_id))return reject("bound_move_group_required");
      const ledger=read?entry:this.entries.get("get_control_state");
      if(!ledger)return reject("move_receipt_lookup_unavailable");
      const children=fleets.map((_,i)=>i?id+".move"+String(i+1).padStart(2,"0"):id);
      const keys=children.map(child=>JSON.stringify([actor.session_id,actor.player_id,child]));
      const key=keys[0],known=this.seen.get(key);
      const intent={...args,fleet_id:fleets[0],fleet_ids:fleets};
      if(!read&&known&&!isDeepStrictEqual(known,intent))return reject("operation_id_conflict");
      const rows:Row[]=fleets.map((fleet_id,i)=>({fleet_id,operation_id:children[i]}));
      const lookup={method:"get_control_state",operation_id:id,move_fleet_ids:fleets};
      let first:ReturnType<typeof readScope>|undefined;
      let replay=read||!!known,attempts=0,reason:string|undefined,target=args.target_system_id;
      const summarize=(status:string,why?:string)=>{
        const queued=rows.filter(x=>x.queue_confirmed===true).length;
        const arrived=rows.filter(x=>x.arrival_confirmed===true).length;
        return this.result({...actor,status,...(first?{country_id:first.country}:{}),data:{
          operation_id:id,method:methodName,target_system_id:target,...pick(args,"target_x_raw","target_y_raw"),fleet_ids:fleets,fleet_results:rows,
          queue_confirmed_count:queued,arrival_confirmed_count:arrived,all_queues_confirmed:queued===fleets.length,
          completion_confirmed:arrived===fleets.length,atomic:false,do_not_retry:true,readback_only:attempts===0,
          attempted_this_call:attempts,...(!replay&&attempts?{not_attempted_this_call:fleets.length-attempts}:{}),
          ...(why?{reason:why}:{}),lookup}}); 
      };
      const sample=async(i:number)=>{
        const request=ledger.spec.inputSchema.safeParse({...actor,operation_id:children[i]});
        if(!request.success||ctx.signal.aborted)return false;
        const v=(await ledger.handler(request.data,{...ctx,inspectRead:true})).structuredContent;
        if(!v||v.status!=="ok"||!object(v.data)||v.session_id!==actor.session_id||v.player_id!==actor.player_id||
          !valid(v.country_id)||actor.country_id!==undefined&&v.country_id!==actor.country_id)return false;
        const context=readScope(v),data=v.data;
        if(first&&!isDeepStrictEqual(first,context))return false;
        if(!Array.isArray(data.operations)||data.operation_count!==data.operations.length||data.operations.length>1)return false;
        first??=context;
        const r=data.operations[0],row=rows[i];
        if(!data.operations.length){
          if(row.receipt_present===true)return false;
          row.receipt_present=false;
          return true;
        }
        if(!object(r)||r.operation_id!==children[i])return false;
        const ordinary=r.method===methodName&&(r.action==null||r.action==="move")&&r.fleet_id===fleets[i];
        if(target===undefined&&ordinary&&valid(r.target_system_id))target=r.target_system_id;
        const match=ordinary&&valid(target)&&target===r.target_system_id&&
          (read||(r.target_x_raw??0)===(args.target_x_raw??0)&&(r.target_y_raw??0)===(args.target_y_raw??0))&&
          (read||Boolean(r.append_queue)===Boolean(args.append_queue)&&Boolean(r.replace_current)===Boolean(args.replace_current));
        const q=Array.isArray(r.native_order_ids)?r.native_order_ids:[];
        const previous=Array.isArray(r.preceding_order_ids)?r.preceding_order_ids:undefined;
        const queue=match&&r.native_confirmed===true&&q.length===1&&valid(q[0])&&
          (r.native_order_id==null||r.native_order_id===q[0])&&
          (!paired||r.execution_verified===true&&r.host_executed===true&&r.peer_executed===true);
        const mission=object(r.mission)?r.mission:{};
        Object.assign(row,pick(r,"status","operation_phase","lifecycle_phase","pending_append","append_queue","replace_current",
          "submitted","reason","order_id","execution_verified","native_confirmed","queue_prefix_preserved",
          "retargeted_in_place","completion_basis","completion_confirmed","readback_confirmed"),
          {receipt_present:true,matching_move:match,queue_confirmed:queue,native_order_id:q.length===1?q[0]:null,
            preceding_order_count:previous?.length,...(previous&&previous.length<=6?{preceding_order_ids:previous}:{}),
            arrival_confirmed:queue&&!failed(r)&&(mission.completion_confirmed===true||r.arrival_confirmed===true||
              !paired&&r.operation_phase==="completed"&&r.event==="fleet_arrived"),
            ...(object(r.mission)?{mission:pick(mission,"state","matching_order_present","system_id","is_moving","in_ftl")}:{} )});
        return true;
      };
      if(!read&&keys.some(k=>this.active.has(k)))return summarize("pending","move_group_in_progress");
      if(!read)for(const k of keys)this.active.add(k);
      try{
        for(let i=0;i<rows.length;i++){
          if(!await sample(i))return summarize("unavailable_action","move_receipt_query_incomplete");
          if(rows[i].receipt_present)replay=true;
        }
        if(rows.some(r=>r.matching_move===false))return summarize("invalid_request","operation_id_conflict");
        if(replay)return summarize("ok",read?undefined:"existing_move_ids_readback_only");
        const orders=children.map((child,i)=>spec.inputSchema.safeParse({...args,fleet_id:fleets[i],operation_id:child,
          ...(paired&&args.expected_world_id===undefined?{expected_world_id:first?.world}:{}),
          ...(paired&&args.expected_control_version===undefined?{expected_control_version:first?.control}:{})}));
        if(orders.some(o=>!o.success))return reject("invalid_group_move");
        const deadline=Date.now()+22000;
        for(let i=0;i<orders.length;i++){
          const order=orders[i];
          if(!order.success||ctx.signal.aborted||Date.now()>=deadline){reason="move_group_stopped_before_next_fleet";break;}
          if(!attempts){
            this.seen.set(key,intent);
            if(this.seen.size>2048)this.seen.delete(this.seen.keys().next().value!);
          }
          ++attempts;
          rows[i].attempted_this_call=true;
          const v=(await handler(order.data,ctx)).structuredContent;
          if(!v||!object(v.data)||v.data.operation_id!==children[i]){reason="move_submission_unknown";break;}
          Object.assign(rows[i],pick(v.data,"reason","operation_phase","submitted","order_id","deduplicated"),{status:v.status});
          if(v.data.deduplicated===true||v.data.readback_only===true||v.data.original_operation_id!==undefined||
             !["ok","accepted","pending","queued","submitted","completed"].includes(String(v.status))){
            reason=String(v.data.reason??"move_not_accepted");break;
          }
          const until=Math.min(deadline,Date.now()+4500);
          for(;;){
            if(!await sample(i)){reason="move_receipt_query_incomplete";break;}
            const row=rows[i];
            if(row.queue_confirmed===true&&!failed(row))break;
            if(!paired||failed(row)||row.matching_move===false||Date.now()>=until){
              reason="move_queue_entry_unconfirmed";break;
            }
            await delay(180,undefined,{signal:ctx.signal});
          }
          if(reason)break;
        }
        return summarize(!reason?"ok":attempts?"partial":"unavailable_action",reason);
      }catch{
        return summarize(attempts?"partial":"unavailable_action",ctx.signal.aborted?"move_group_interrupted":"move_receipt_query_incomplete");
      }finally{
        if(!read)for(const k of keys)this.active.delete(k);
      }
    }};
  }
}
