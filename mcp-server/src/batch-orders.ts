import { randomUUID } from "node:crypto";
import { isDeepStrictEqual } from "node:util";
import { z } from "zod";
import { layout } from "./decision-text.js";
import { receiptFacts } from "./brief-receipt.js";
import { OrderBook, type Identity } from "./order-book.js";
import { missionMethods } from "./p0-business.js";
import { buildId, objectId, playerId, sessionId } from "./protocol.js";
import { readScope } from "./player-view.js";
import { READ_BUDGET, resultScope } from "./response-page.js";
import { bytes, invalidFields, label, matchesObserver, pick, problem, readScopeMatches, record, resolveCall, result,
  scope, word, type Entry, type PlayerReadContext, type Row } from "./player-dispatch.js";

const ids=z.array(label).min(1).max(8);
const item=z.object({method:word,op:word.optional(),operation_id:label,
  params:z.record(word,z.unknown()),after:ids.optional().describe("Earlier operation_id values. Requires confirmed completion, not acceptance."),
  note:z.string().trim().min(1).max(240).optional().describe("Optional reminder. Never submitted to the game.")}).strict();
const submission=z.object({session_id:sessionId,player_id:playerId,country_id:objectId.optional(),p0:z.literal(true).optional(),
  batch_id:label,orders:z.array(item).min(1).max(8),view:z.enum(["decision","records"]).optional()}).strict();
const lookup={batch_id:label.optional(),operation_ids:ids.optional(),resume_orders:z.literal(true).optional(),
  order_offset:z.number().int().min(0).optional(),order_cursor:z.string().uuid().optional()};
const allowed=new Set([...missionMethods,"queue_construction","set_research"]);
const halted=new Set(["session_changed","resync_required","game_not_loaded","game_process_exited","game_not_running","not_bound","stop_requested","handback_in_progress",
  "control_released","cancelled","disconnected","paired_execution_error","outcome_unknown","world_changed","multiplayer_unsupported",
  "pipe_connection_lost","pipe_not_available","request_timeout","invalid_pipe_response","pipe_connect_failed","pipe_connect_timeout"]);
const common=(v:Row)=>record(v.data)?v.data:{};
function operation(v:Row,id:string){
  const d=common(v);
  const op=record(d.operation)?d.operation:Array.isArray(d.operations)&&d.operations.length===1?d.operations[0]:undefined;
  return record(op)&&op.operation_id===id?op:undefined;
}
function identity(v:Row):Identity|undefined{
  const s=readScope(v);
  if(typeof s.session!=="string"||typeof s.player!=="string"||typeof s.country!=="number"||
     s.build!==buildId||s.generation==null)return;
  if(s.player.startsWith("p0-")&&(typeof s.world!=="string"||s.control==null))return;
  return {session:s.session,player:s.player,country:s.country,generation:String(s.generation),
    ...(typeof s.world==="string"?{world:s.world}:{})};
}
function blocked(v:Row,verifiedPending=false){
  const d=common(v),p=record(d.p0)?d.p0:{};
  return (!verifiedPending&&halted.has(String(v.status)))||halted.has(String(d.reason))||d.stop_requested===true||
    p.stop_requested===true||p.release_requested===true||p.connection_verified===false||
    p.world_verified===false||p.members_verified===false||p.owner_verified===false||p.execution_fault===true;
}
// A dual command can have its execution confirmed while production is still
// queued. Prior-pair receipts are valuable for reconciliation only.
export function dependencyMet(op:Row,control?:unknown){
  if(control!==undefined&&(op.execution_verified!==true||op.control_version!==control||op.prior_pair===true))return false;
  if(op.submitted===false||op.partial_execution===true||op.operation_confirmed===false||op.readback_confirmed===false||
     op.lifecycle_phase==="queued"||op.completion_confirmed===false||op.delivery_confirmed===false||
     op.execution_stage==="dual_queue_confirmed"&&op.completion_confirmed!==true&&op.delivery_confirmed!==true)return false;
  if(op.proposal_state!=null&&op.completion_confirmed!==true)return false;
  if(op.operation_phase==="completed")return op.operation_confirmed===true||op.readback_confirmed===true;
  if(op.operation_phase==="effect_observed")return op.effect_observed===true;
  if(op.operation_phase==="response_confirmed")return op.response_confirmed===true&&op.completion_confirmed===true;
  return op.operation_phase==="war_ended"&&op.completion_confirmed===true;
}
function summary(v:Row,id:string){
  const facts=receiptFacts(v,id);
  if(bytes(facts)<2200)return facts;
  return {...pick(facts,["operation_status","reason","submitted","operation_phase","operation_confirmed","execution_verified",
    "charge_confirmed","delivery_confirmed","completion_confirmed","refund_confirmed","partial_execution",
    "operation_in_reply","execution_stage",
    "readback_confirmed","delivered","queued","charged","queue_id","refunded","do_not_retry"]),detail_required:true};
}
function actorFields(who:Row){
  return !!who.session_id&&!!who.player_id&&(who.player_id==="p0-"+who.session_id?
    who.p0===true&&who.country_id!=null:who.p0===undefined&&who.country_id===undefined);
}

export class BatchOrders{
  private readonly book:OrderBook;
  private busy=false;
  // Pin only original IDs for the duration of a scan. New orders and
  // completions may reorder the live journal between pages. Every receipt
  // and the live session are re-read even when an old cursor is retried.
  private readonly scans=new Map<string,{binding:ReturnType<typeof readScope>;epoch:number;
    batch?:string;resume:boolean;ids:string[];offset:number}>();
  private saveScan(scan:NonNullable<ReturnType<typeof this.scans.get>>){
    while(this.scans.size>=32)this.scans.delete(this.scans.keys().next().value!);
    const token=randomUUID();
    this.scans.set(token,scan);
    return token;
  }
  constructor(private readonly entries:Map<string,Entry>,private readonly epoch:()=>number,dir?:string){
    this.book=new OrderBook(dir);
  }
  private async control(who:Row,ctx:PlayerReadContext,id?:string):Promise<Row>{
    const entry=this.entries.get("get_control_state");
    const input=entry?.spec.inputSchema.safeParse({...who,...(id?{operation_id:id}:{})});
    if(!entry||!input?.success)return {status:"control_lookup_unavailable"};
    if(ctx.signal.aborted)return {status:"cancelled"};
    const v=(await entry.handler(input.data,{...ctx,inspectRead:true,receiptOnly:true})).structuredContent;
    if(!v||v.status!=="ok")return {status:v?.status??"control_lookup_unavailable",reason:v&&common(v).reason};
    if(!matchesObserver(who,v)||!identity(v))return {status:"session_changed"};
    return v;
  }
  entry():Entry{
    return {spec:{description:"Submit up to 8 normal business orders in sequence. Not atomic. Use original method/op and params including required commit/confirm fields, one operation_id per item. Never put holds, release or session changes here. Check originals via control/state with batch_id or operation_ids.",
      inputSchema:submission,annotations:{readOnlyHint:false,destructiveHint:true,openWorldHint:false}},
      handler:async(args,ctx)=>{
        if(this.busy)return problem("business_batch_in_progress");
        this.busy=true;
        try{return await this.run(args as z.infer<typeof submission>,ctx);}
        finally{this.busy=false;}
      }};
  }
  wrapLookup(entry:Entry):Entry{
    const {spec,handler}=entry;
    return {spec:{...spec,description:spec.description+" Query up to eight original operation_ids, one batch_id or resume_orders=true for control and recent orders. Continue with next_receipt.params.order_cursor.",
      inputSchema:spec.inputSchema.extend(lookup)},handler:async(args,ctx)=>{
      if(!Object.keys(lookup).some(k=>args[k]!==undefined))return handler(args,ctx);
      if([args.batch_id,args.operation_ids,args.resume_orders,args.order_cursor].filter(Boolean).length!==1||
         args.order_cursor!==undefined&&args.order_offset!==undefined||
         Object.keys(args).some(k=>!scope.includes(k)&&!Object.hasOwn(lookup,k)&&!["view","brief"].includes(k)))
        return problem("choose_batch_id_operation_ids_or_resume_orders");
      const who=pick(args,scope);
      if(!actorFields(who))return problem("bound_actor_required");
      const current=await this.control(who,ctx);
      if(current.status!=="ok")return result(current);
      const actor=identity(current)!,binding=readScope(current),d=common(current);
      const epoch=this.epoch(),scan=this.scans.get(String(args.order_cursor));
      if(args.order_cursor&&(!scan||scan.epoch!==epoch||!isDeepStrictEqual(scan.binding,binding)))
        return problem("order_cursor_expired_or_scope_changed",{readback_only:true,
          hint:"Restart resume_orders or use the original IDs on the verified binding. Do not resubmit."});
      const batch=scan?.batch??args.batch_id as string|undefined,resume=scan?.resume??args.resume_orders===true;
      let records:ReturnType<OrderBook["list"]>,indexUnavailable=false;
      try{records=this.book.list(actor,batch).reverse();}
      catch{
        if(batch&&!scan)return problem("batch_index_unavailable_use_operation_ids");
        records=[];indexUnavailable=true;
      }
      const live=["unresolved_operations","operations"].flatMap(k=>Array.isArray(d[k])?
        d[k].filter(record).map(v=>v.operation_id).filter((id):id is string=>label.safeParse(id).success):[]);
      const requested=args.operation_ids as string[]|undefined;
      const reconcile=["prior_pair_operation_ids","reconcile_ids","p0_operation_ids"].flatMap(k=>
        Array.isArray(d[k])?d[k].filter((id):id is string=>label.safeParse(id).success):[]);
      const selected=scan?.ids??requested??[...new Set([...(resume?[...live,...reconcile.reverse()]:[]),...records.map(r=>r.operation_id)])];
      const offset=scan?.offset??Number(args.order_offset??0),results:Row[]=[];
      if(offset>selected.length)return problem("order_offset_out_of_range",{count:selected.length});
      let mixed=false;
      let stop:string|undefined;
      for(const id of selected.slice(offset,offset+8)){
        const reply=await this.control(who,ctx,id);
        if(reply.status!=="ok"||!readScopeMatches(binding,readScope(reply))||epoch!==this.epoch()){
          stop=reply.status==="ok"?"scope_changed":String(reply.status);break;
        }
        const later=reply.revision!==current.revision||reply.game_date!==current.game_date;
        mixed ||= later;
        const row=records.find(r=>r.operation_id===id),op=operation(reply,id);
        results.push({operation_id:id,batch_id:row?.batch_id,note:row?.note,method:op?.method??row?.method,
          ...(later?{revision:reply.revision,game_date:reply.game_date}:{}),
          ...(op?{...summary(reply,id),status:op.status??"observed"}:row?.client_rejection?
            {status:row.rejection_status??"invalid_request",submitted:false,reason:row.client_rejection}:
            {status:"outcome_unknown",reason:"original_receipt_not_visible",do_not_retry:true})});
      }
      const tail=offset+results.length,more=tail<selected.length;
      const token=more&&!stop?this.saveScan({binding,epoch,batch,resume,ids:selected,offset:tail}):undefined;
      return layout(result({status:stop??"ok",...who,country_id:actor.country,game_date:current.game_date,revision:current.revision,
        result_scope:resultScope(current),data:{readback_only:true,batch_id:batch,build_id:binding.build,
          session_generation:binding.generation,world_id:binding.world,control_version:binding.control,
          ...(mixed?{mixed_revisions:true}:{}),
          ...(indexUnavailable?{local_order_index_unavailable:true}:{}),
          ...(resume?{control:controlFacts(current),coverage:"recent_native_and_local_batch_records"}:{}),
          ...(batch&&!selected.length?{reason:"batch_not_in_local_index_use_operation_ids"}:{}),
          results,...(token?{next_order_offset:tail,next_receipt:{method:"get_control_state",params:{order_cursor:token}}}:
            more?{readback_incomplete:true,remaining: selected.length-tail,unread_operation_ids:selected.slice(tail,tail+8)}:{})}},
        !!stop),args.view??"decision");
    }};
  }
  private async run(args:z.infer<typeof submission>,ctx:PlayerReadContext){
    const who=pick(args,scope),rows:Row[]=[],{batch_id,orders}=args;
    if(!actorFields(who))return problem("bound_actor_required");
    const orderIds=orders.map(o=>o.operation_id);
    if(new Set(orderIds).size!==orderIds.length)return problem("duplicate_operation_id_in_batch");
    const current=await this.control(who,ctx);
    if(current.status!=="ok")return result(current);
    const actor=identity(current)!,binding=readScope(current),epoch=this.epoch();
    const completed=new Set<string>();
    let stop:string|undefined;
    for(const [index,q] of orders.entries()){
      const id=q.operation_id,base={index,operation_id:id,method:q.method};
      const refuse=(reason:string,extra:Row={})=>rows.push({...base,status:"not_submitted",submitted:false,reason,...extra});
      if(ctx.signal.aborted||epoch!==this.epoch()){stop=ctx.signal.aborted?"cancelled":"scope_changed";break;}
      const call=resolveCall(q.method,q.op,q.params);
      if("reason" in call){refuse(call.reason,{ops:call.ops});continue;}
      const {method,params}=call,entry=this.entries.get(method);
      base.method=method;
      if(!entry||entry.spec.annotations.readOnlyHint||!allowed.has(method)||
         method==="set_domain_control"&&(!params.action||params.domain!==undefined||params.enabled!==undefined&&params.action!=="auto_research")||
         params.p0_accept!==undefined||params.scope!==undefined||params.granted_methods!==undefined){
        refuse("business_order_required");continue;
      }
      if(params.operation_id!==undefined&&params.operation_id!==id){refuse("operation_id_conflict");continue;}
      if(Number(params.count)>1||Number(params.ship_count)>1){
        refuse("one_original_per_item",{hint:"Use one item per ship or the standalone ship series."});continue;
      }
      const schema=entry.spec.inputSchema;
      const expected=who.p0?{
        ...(schema.shape.expected_world_id?{expected_world_id:binding.world}:{}),
        ...(schema.shape.expected_control_version?{expected_control_version:binding.control}:{})}:{};
      const parsed=schema.safeParse({...expected,...params,...who,operation_id:id});
      if(!parsed.success){refuse("order_fields_mismatch",{fields:invalidFields(parsed.error)});continue;}
      if(q.after?.some(k=>!orderIds.slice(0,index).includes(k))){refuse("dependency_must_precede_order");continue;}
      const prior=await this.control(who,ctx,id);
      if(prior.status!=="ok"||!readScopeMatches(binding,readScope(prior))||epoch!==this.epoch()){
        stop=prior.status==="ok"?"scope_changed":String(prior.status);break;
      }
      const original=operation(prior,id);
      let existing;
      try{existing=this.book.find(actor,id);}catch{stop="batch_index_unavailable";break;}
      if(existing&&(existing.method!==method||!isDeepStrictEqual(existing.intent,params)||
          !isDeepStrictEqual(existing.after,q.after))||original&&original.method!==method){
        refuse("operation_id_conflict",{readback_only:true});continue;
      }
      if(original){
        rows.push({...base,...summary(prior,id),readback_only:true,...(!existing?{intent_unverified:true}:{}),status:original.status??"observed"});
        // An existing native receipt alone does not prove that this batch supplied the same intent.
        if(existing&&dependencyMet(original,who.p0?binding.control:undefined)&&!receiptFacts(prior,id).other_receipt_values)completed.add(id);
        continue;
      }
      const d=common(prior);
      if(existing?.client_rejection){
        rows.push({...base,status:existing.rejection_status??"invalid_request",reason:existing.client_rejection,readback_only:true,submitted:false});
        continue;
      }
      if(existing||!Array.isArray(d.operations)||d.operation_count!==0||d.operations.length!==0){
        rows.push({...base,status:"outcome_unknown",readback_only:true,do_not_retry:true,reason:"original_receipt_unconfirmed"});
        if(!existing){stop="ledger_unavailable";break;}
        continue;
      }
      if(blocked(prior)||ctx.signal.aborted){stop=ctx.signal.aborted?"cancelled":"control_unavailable";break;}
      const missing=q.after?.filter(k=>!completed.has(k));
      if(missing?.length){refuse("awaiting_confirmed_predecessor",{after:missing});continue;}
      // No await between the durable reservation and invoking the exact single
      // order handler. Its normal Hold, native validation and dedupe all apply.
      try{
        if(this.book.reserve({actor,batch_id,operation_id:id,method,intent:params,after:q.after,
            when:Date.now(),control:binding.control,note:q.note})){stop="order_already_reserved";break;}
      }catch{stop="batch_index_unavailable";break;}
      let reply:Row|undefined;
      try{reply=(await entry.handler(parsed.data,ctx)).structuredContent;}
      catch{/* A transport interruption is not evidence of rejection. */}
      if(!reply){
        rows.push({...base,status:"outcome_unknown",do_not_retry:true});stop="outcome_unknown";break;
      }
      const data=common(reply);
      if(reply.session_id!=null&&reply.session_id!==actor.session||reply.country_id!=null&&reply.country_id!==actor.country||
          data.operation_id!=null&&data.operation_id!==id){
        rows.push({...base,status:"outcome_unknown",do_not_retry:true});stop="scope_changed";break;
      }
      rows.push({...base,...summary(reply,id),status:reply.status});
      if((reply.status==="invalid_request"||data.stage==="before_dispatch")&&typeof reply.status==="string"&&
         data.submitted===false&&typeof data.reason==="string"&&
         !data.operation_id&&!data.operation&&!data.readback_required&&!data.outcome_unknown){
        try{this.book.rejected(actor,id,data.reason,reply.status);}
        catch{stop="batch_index_unavailable";break;}
      }
      // An explicit native submission on the same SP writer still requires
      // its own readback. An unrelated order gets its normal fresh checks.
      // Nothing here resolves the pending order or releases a dependency.
      const pending=!who.p0&&reply.status==="outcome_unknown"&&data.same_writer_submission_verified===true&&
        data.operation_id===id&&data.submitted===true&&data.do_not_retry===true&&this.epoch()===epoch;
      if(blocked(reply,pending)){stop=String(data.reason??reply.status);break;}
      if(orders.slice(index+1).some(o=>o.after?.includes(id))){
        const checked=await this.control(who,ctx,id);
        if(checked.status!=="ok"||!readScopeMatches(binding,readScope(checked))){stop="order_recheck_unavailable";break;}
        const op=operation(checked,id);
        if(op?.method===method&&dependencyMet(op,who.p0?binding.control:undefined)&&!receiptFacts(checked,id).other_receipt_values)completed.add(id);
      }
    }
    const unsent=orders.slice(rows.length).map(q=>q.operation_id);
    const answer={status:stop?"batch_stopped":"ok",result_scope:resultScope(current),...who,country_id:actor.country,
      data:{batch_id,atomic:false,reason:stop,not_attempted:unsent,results:rows,
        next_receipt:{method:"get_control_state",params:{operation_ids:orderIds}},
        completion:"per_order_only"}};
    if(bytes(answer)>READ_BUDGET)answer.data.results=rows.map(row=>({...pick(row,["index","operation_id","status","operation_phase",
      "reason","submitted","readback_only","do_not_retry"]),detail_required:true}));
    return layout(result(answer,!!stop&&!rows.length),args.view??"decision");
  }
}
function controlFacts(v:Row){
  const d=common(v),c=record(d.control_readback)?d.control_readback:d;
  const selected=["active","owner","new_orders_allowed_by_strategy","country_id","generation","fault"];
  return {...pick(d,["stop_requested","writes_allowed","requires_confirmation","session_generation","operation_count",
    "more_operations","unresolved_count","pending_event_count","event_cursor","prior_pair_operation_ids","reconcile_before"]),
    full_strategy:record(c.full_strategy)?pick(c.full_strategy,selected):undefined,
    p0:record(d.p0)?pick(d.p0,["world_id","hold_operation_id","control_version","mask","control_released","connection_verified"]):undefined};
}
