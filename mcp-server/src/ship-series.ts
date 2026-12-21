import { setTimeout as delay } from "node:timers/promises";
import { isDeepStrictEqual } from "node:util";
import type { CallToolResult } from "@modelcontextprotocol/sdk/types.js";
import { z } from "zod";
import type { Spec } from "./model-layer.js";
import type { PlayerReadContext } from "./player-tools.js";
import { readScope } from "./player-view.js";

type Row=Record<string,unknown>;
type Entry={spec:Spec;handler:(args:Row,ctx:PlayerReadContext)=>Promise<CallToolResult>};
const object=(v:unknown):v is Row=>!!v&&typeof v==="object"&&!Array.isArray(v);
const pick=(r:Row,keys:string[])=>Object.fromEntries(keys.filter(k=>r[k]!==undefined).map(k=>[k,r[k]]));
const validId=(x:unknown)=>typeof x==="number"&&Number.isSafeInteger(x)&&x>=0&&x<0xffffffff;
const shipMethods=["build_military_ship","build_colony_ship"];
const detail=["method","status","operation_phase","submitted","reason","build_token","order_id","queue_id","queue_item_id",
  "starbase_id","design_id","requested_design_id","ship_role","species_id","ship_id","fleet_id","charge_confirmed",
  "delivery_confirmed","cancellation_confirmed","completion_confirmed","execution_verified","host_executed","peer_executed",
  "readback_confirmed","deduplicated","cancel_operation_id","original_operation_id"];
const terminal=(r:Row)=>["rejected","cancelled","failed","interrupted","expired","outcome_unknown"].includes(String(r.operation_phase));
const queued=(r:Row,paired:boolean)=>validId(r.queue_id)&&validId(r.queue_item_id)&&!terminal(r)&&
  ["accepted","completed"].includes(String(r.operation_phase))&&
  (!paired||(r.execution_verified===true&&r.peer_executed===true&&r.host_executed===true));

// Each child uses the ordinary ship command and its own game-side receipt.
// The first operation ID is also the caller's lookup key. A repeat only
// reconciles receipts. Never infer that an absent receipt permits a retry.
export class ShipSeries {
  private active=new Set<string>();
  private seen=new Map<string,Row>();
  constructor(private entries:Map<string,Entry>,private result:(v:Row)=>CallToolResult){}
  wrap(method:string,entry:Entry):Entry{
    const read=method==="get_control_state";
    if(!read&&!shipMethods.includes(method))return entry;
    const {handler,spec}=entry;
    const inputSchema=read?spec.inputSchema.extend({
      ship_count:z.number().int().min(2).max(10).optional().describe("Read a ship series by its first operation_id and original count.")
    }):spec.inputSchema.extend({
      count:z.number().int().min(1).max(10).optional().describe("Ships of this exact selection. For 2-10 give one unique operation_id or matching build_token of up to 57 characters. Stops at the first unconfirmed queue entry.")
    });
    const description=spec.description+(read?" For a ship series supply operation_id and ship_count.":
      " For count>1 use one unique ID for the series. Later ships have suffixes .ship02 to .ship10. Check each receipt. No automatic retry or rollback.");
    return {spec:{...spec,inputSchema,description},handler:async(input,ctx)=>{
      const args={...input},field=read?"ship_count":"count";
      const count=Number(args[field]??1);
      delete args[field];
      if(count===1)return handler(args,ctx);
      const op=args.operation_id??args.build_token;
      const reject=(reason:string)=>this.result({status:"invalid_request",data:{reason,submitted:false,operation_id:op}});
      if(!Number.isSafeInteger(count)||count<2||count>10||typeof op!=="string"||!/^[A-Za-z0-9_.-]{1,57}$/.test(op)||
         args.build_token!==undefined&&args.build_token!==op)return reject("ship_series_requires_one_id_up_to_57_characters");
      const actor=pick(args,["session_id","player_id","country_id","p0"]);
      if(read&&Object.keys(args).some(k=>k!=="operation_id"&&!Object.hasOwn(actor,k)))return reject("choose_one_receipt_view");
      const paired=actor.p0===true;
      if(!actor.session_id||!actor.player_id||paired&&!validId(actor.country_id))return reject("bound_ship_series_required");
      const ledger=read?entry:this.entries.get("get_control_state");
      if(!ledger)return reject("receipt_lookup_unavailable");
      const ids=Array.from({length:count},(_,i)=>i?op+".ship"+String(i+1).padStart(2,"0"):op);
      const keys=ids.map(id=>JSON.stringify([actor.session_id,actor.player_id,id]));
      const key=keys[0],known=this.seen.get(key);
      const intent={...args,operation_id:op,build_token:op,count,method};
      if(!read&&known&&!isDeepStrictEqual(known,intent))return reject("operation_id_conflict");
      const rows:Row[]=ids.map((id,i)=>({index:i+1,operation_id:id}));
      let first:ReturnType<typeof readScope>|undefined;
      let attempts=0,replay=read||!!known,reason:string|undefined;
      const summarize=(status:string,why?:string)=>{
        const n=rows.filter(r=>r.queued_confirmed===true).length;
        const delivered=rows.filter(r=>r.delivery_confirmed===true&&validId(r.ship_id)).length;
        const answer=this.result({...actor,...(first?{country_id:first.country}:{}),status,data:{
          operation_id:op,ship_count:count,ship_receipts:rows,queue_confirmed_count:n,delivery_confirmed_count:delivered,
          readback_only:!attempts,do_not_retry:true,attempted_this_call:attempts,
          ...(!replay&&attempts?{not_attempted_this_call:count-attempts}:{}),
          ...(why?{reason:why}:{}),lookup:{method:"get_control_state",operation_id:op,ship_count:count},
          hint:"逐艘核对原单。已入队和已交船分别计数。查不到回执时不要补单。"}});
        return status==="partial"||status==="pending"?{...answer,isError:false}:answer;
      };
      if(!read&&keys.some(k=>this.active.has(k)))return summarize("pending","ship_series_in_progress");
      if(!read)for(const k of keys)this.active.add(k);
      const lookup=async(i:number)=>{
        const request=ledger.spec.inputSchema.safeParse({...actor,operation_id:ids[i]});
        if(!request.success||ctx.signal.aborted)return false;
        const s=(await ledger.handler(request.data,{...ctx,inspectRead:true})).structuredContent;
        if(!s||s.status!=="ok"||!object(s.data)||s.session_id!==actor.session_id||s.player_id!==actor.player_id||
           !validId(s.country_id)||actor.country_id!==undefined&&s.country_id!==actor.country_id)return false;
        const scope=readScope(s),d=s.data;
        if(first&&!isDeepStrictEqual(first,scope))return false;
        if(!Array.isArray(d.operations)||d.operation_count!==d.operations.length||d.operations.length>1)return false;
        first??=scope;
        if(!d.operations.length){
          if(rows[i].receipt_present===true)return false;
          rows[i].receipt_present=false;
          return true;
        }
        const r=d.operations[0];
        if(!object(r)||r.operation_id!==ids[i])return false;
        const matching=shipMethods.includes(String(r.method))&&(read||r.method===method)&&
          (r.build_token===undefined||r.build_token===ids[i]);
        rows[i]={...rows[i],...pick(r,detail),receipt_present:true,matching_method:matching,
          queued_confirmed:matching&&r.build_token===ids[i]&&queued(r,paired)};
        return true;
      };
      try{
        for(let i=0;i<count;i++){
          if(!await lookup(i))return summarize("unavailable_action","ship_receipt_query_incomplete");
          if(rows[i].receipt_present)replay=true;
        }
        if(rows.some(r=>r.matching_method===false))return summarize("invalid_request","operation_id_conflict");
        if(replay)return summarize("ok",!read?(known?"original_ship_series_readback":"existing_ship_ids_readback_only"):undefined);
        const orders=ids.map(id=>spec.inputSchema.safeParse({...args,operation_id:id,build_token:id,
          ...(paired&&args.expected_world_id===undefined?{expected_world_id:first?.world}:{}),
          ...(paired&&args.expected_control_version===undefined?{expected_control_version:first?.control}:{})}));
        if(orders.some(o=>!o.success))return reject("invalid_ship_selection");
        const deadline=Date.now()+20000;
        const items=new Set<string>();
        for(let i=0;i<count;i++){
          const order=orders[i];
          if(!order.success||ctx.signal.aborted||Date.now()>=deadline){reason="series_stopped_before_next_ship";break;}
          if(!attempts){
            this.seen.set(key,intent);
            if(this.seen.size>2048)this.seen.delete(this.seen.keys().next().value!);
          }
          attempts++;
          rows[i].attempted_this_call=true;
          const answer=(await handler(order.data,ctx)).structuredContent;
          const d=answer?.data;
          if(!answer||!object(d)||d.operation_id!==ids[i]){
            reason="ship_result_unknown";break;
          }
          Object.assign(rows[i],pick(d,detail),{status:answer.status,method});
          if(d.deduplicated===true||d.readback_only===true||d.original_operation_id!==undefined||
            !["ok","accepted","queued","completed","pending","submitted"].includes(String(answer.status))){
            reason=String(d.reason??(d.deduplicated?"original_order_readback":"ship_not_accepted"));break;
          }
          const until=Math.min(deadline,Date.now()+4400);
          for(;;){
            if(!await lookup(i)){reason="ship_receipt_query_incomplete";break;}
            const r=rows[i];
            if(r.queued_confirmed===true)break;
            if(!paired||r.matching_method===false||terminal(r)||Date.now()>=until){
              reason="ship_queue_entry_unconfirmed";break;
            }
            await delay(180,undefined,{signal:ctx.signal});
          }
          if(reason)break;
          const item=String(rows[i].queue_id)+"/"+String(rows[i].queue_item_id);
          if(items.has(item)){reason="duplicate_ship_queue_entry";rows[i].queued_confirmed=false;break;}
          items.add(item);
        }
        return summarize(!reason?"ok":attempts?"partial":"unavailable_action",reason);
      }catch{
        return summarize(attempts?"partial":"unavailable_action",ctx.signal.aborted?"series_interrupted":"ship_receipt_query_incomplete");
      }finally{
        if(!read)for(const k of keys)this.active.delete(k);
      }
    }};
  }
}
