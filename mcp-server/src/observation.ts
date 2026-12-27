import { randomUUID } from "node:crypto";
import { isDeepStrictEqual } from "node:util";
import { z } from "zod";
import { contentQuerySchema, enrich } from "./content-index.js";
import type { Response } from "./protocol.js";
import { includeFields, includeSchema } from "./brief-groups.js";
import { decisionRecords, layout, responseView as view } from "./decision-text.js";
import { readScope } from "./player-view.js";
import { inspectFragments } from "./player-inspect-page.js";
import { gameDay } from "./l0-delivery.js";
import { buildingRead, combinedReads } from "./read-options.js";
import { bounded, cleanText, decisionTables, decisionView, READ_BUDGET, resultScope } from "./response-page.js";
import { bytes, invalidFields, label, matchesObserver, pick, problem, readScopeMatches, record, resolveCall,
  result, scope, scopedRead, word, type Entry, type PlayerReadContext, type Row } from "./player-dispatch.js";

const query=z.object({
  method:word,op:word.optional(),tag:label.optional(),
  params:z.record(word,z.unknown()).optional().describe("Exact read filters. Identity is supplied once by the batch."),
  include:includeSchema.optional(),content:contentQuerySchema.optional()
}).strict();
type Query={method:string;op?:string;tag?:string;params?:Row;include?:z.infer<typeof includeSchema>;content?:z.infer<typeof contentQuerySchema>};
type Scope=ReturnType<typeof readScope>;
type Source={method:string;input:Row;reply:Response;index:number};
type Sample={scope:Scope;key:{method:string;input:Row;mode:unknown;include?:Query["include"];content?:Query["content"]};
  revision:number;date:string|null;data:Row;index:number;tag?:string};
type Clock={revision:number;date:string|null;mixed:boolean;mixedDates:boolean};
type Detail={meta:Row;parts:ReturnType<typeof inspectFragments>;cost:number;expires:number;
  sample?:Sample;index:number;more:boolean};
type Page={request:Row;epoch:number;binding:Scope;clock?:Clock;detail?:Detail;offset?:number};
function observed(clock:Clock|undefined,v:Response):Clock{
  const next=clock?{...clock,mixed:clock.mixed||clock.revision!==v.revision,
    mixedDates:clock.mixedDates||clock.date!==v.game_date}:
    {revision:v.revision,date:v.game_date,mixed:false,mixedDates:false};
  // Paired L1 also samples separate economics, research and war frames.
  // A single status envelope can therefore already span a day boundary.
  if(record(v.data.samples))for(const s of Object.values(v.data.samples)){
    if(!record(s)||s.status!=="ok")continue;
    next.mixed ||= typeof s.revision==="number"&&s.revision!==next.revision;
    next.mixedDates ||= typeof s.game_date==="string"&&s.game_date!==next.date;
  }
  return next;
}
function batchHeader(who:Row,active?:Scope,clock?:Clock){
  return {result_scope:resultScope(who),...who,country_id:active?.country??who.country_id,
    build_id:active?.build,session_generation:active?.generation,world_id:active?.world,control_version:active?.control,
    atomic:false,mixed_revisions:clock?.mixed??false,...(clock?.mixedDates?{mixed_dates:true,first_game_date:clock.date}:{})};
}

// The paired-read envelope includes the entire effective grant and the
// variant menu. Refer only to an identical, already delivered item on this
// page. The tracked sample still contains the original facts in full.
export function sharePairedRead(data:Row,rows:Row[]):Row{
  const p=data.p0;
  if(!record(p)||!record(p.actions)||Object.hasOwn(data,"p0_same_as_index"))return data;
  const source=rows.find(r=>r.status==="ok"&&!r.response_incomplete&&record(r.data)&&isDeepStrictEqual(r.data.p0,p));
  if(!source)return data;
  const {p0,...rest}=data;
  return {...rest,p0_same_as_index:source.index};
}
const statusErrors=new Set(["session_changed","player_changed","game_not_running","game_process_exited",
  "disconnected","identity_changed","stop_requested","control_released","wrong_session","world_changed"]);
const boundary=["build_id","session_generation"];
const head=["reason","operation_id","submitted","effect_observed","response_incomplete","next_offset","next_page","has_more","next_definition_offset"];
const cacheBudget=8*1024*1024;
function snapshot(data:Row,meta:Row,index:number,more:boolean,sample?:Sample):Detail|undefined{
  if(bytes(data)>cacheBudget)return;
  const parts=inspectFragments(data),cost=bytes(parts)+(sample?bytes(sample):0);
  if(cost<=cacheBudget)return {meta,parts,cost,expires:Date.now()+300000,index,more,sample};
}
const important=(v:Row)=>({...pick(v,head),...v});
const cut=(v:Row,keys:string[])=>Object.fromEntries(Object.entries(v).filter(([k])=>!keys.includes(k)));
function pageIncomplete(d:Row){
  const nested=(value:unknown):boolean=>record(value)&&(value.truncated===true||
    value.has_more===true||value.next_offset!=null||value.candidate_readback_complete===false||
    (record(value.page)&&(value.page.next_offset!=null||Number(value.page.offset)>0)));
  return (record(d.samples)&&Object.values(d.samples).some(s=>!record(s)||s.status!=="ok"||
      s.readback_complete===false||nested(s)||nested(s.values)))||
    nested(d.page)||record(d.page)&&Number(d.page.offset)>0||nested(d.content)||
    (record(d.projection)&&Array.isArray(d.projection.unmatched)&&d.projection.unmatched.length>0)||
    (record(d.next_receipt)&&record(d.next_receipt.arguments)&&Object.keys(d.next_receipt.arguments).some(k=>k.endsWith("_receipt_offset")))||
    (record(d.areas)&&Object.values(d.areas).some(nested))||d.resource_rows_complete===false||
    d.response_incomplete===true||d.journal_available===false&&d.needs_full_snapshot===true||d.scan_revision_changed===true||d.collection_verified===false||
    d.readback_complete===false||d.truncated===true||d.has_more===true||Object.entries(d).some(([key,value])=>
      /^next_(?:.*_)?(?:offset|page|cursor)$/.test(key)&&value!=null&&value!==false);
}

// A delta describes the observed projection, never a change of ownership or a
// deletion in the game. A disappearing row cannot stand in for a death event.
// Arrays use their positions within this exact page, with a new length on shrink.
function changes(old:Row,next:Row){
  const edit:Row[]=[];
  const visit=(before:unknown,after:unknown,path:(string|number)[])=>{
    if(edit.length>64||isDeepStrictEqual(before,after))return;
    const start=edit.length;
    if(path.length<6&&record(before)&&record(after)){
      for(const k of Object.keys(before))if(!Object.hasOwn(after,k)){
        edit.push({path:[...path,k],absent:true});
        if(edit.length>64)return;
      }
      for(const [k,x] of Object.entries(after))visit(before[k],x,[...path,k]);
    }else if(path.length<6&&Array.isArray(before)&&Array.isArray(after)){
      if(before.length>after.length)edit.push({path,length:after.length});
      for(let i=0;i<after.length&&edit.length<=64;i++)visit(before[i],after[i],[...path,i]);
    }else edit.push({path,value:after});
    // Many adjacent cells can change together at month end. Replace their
    // common subtree only when the exact value costs less than the edits.
    if(path.length&&edit.length-start>1){
      const branch={path,value:after};
      if(edit.length>64||bytes(branch)<bytes(edit.slice(start)))edit.splice(start,edit.length-start,branch);
    }
  };
  visit(old,next,[]);
  return edit;
}
function delta(previous:Sample|undefined,current:Sample){
  const d=current.data,full=()=>({data:decisionTables(important(d))});
  if(!previous)return full();
  const then=gameDay(previous.date),now=gameDay(current.date);
  if(!isDeepStrictEqual(previous.scope,current.scope)||previous.revision>current.revision||
      (then!=null&&now!=null&&then>now))return {...full(),reset:"scope_or_time_changed"};
  if(pageIncomplete(previous.data)||pageIncomplete(d))return {...full(),reset:"incomplete_range"};
  const edit=changes(previous.data,d);
  if(!edit.length)return {unchanged:true,base_revision:previous.revision};
  const patch={changes:edit,base_revision:previous.revision},fresh=full();
  return edit.length<65&&bytes(patch)<bytes(fresh)?patch:fresh;
}
// An unfiltered late-game fleet list can exceed the entire response budget.
// Page at the original read so the continuation, offset and sampled filters agree.
function decisionPaging(method:string,input:Row,mode:unknown){
  if(method==="get_fleets"&&(mode==="decision"||mode==="records")&&
    input.limit===undefined&&input.fleet_id===undefined&&!input.retrofit_options&&
    input.list_key===undefined&&input.megastructure_offset===undefined)input.limit=16;
}
async function render(method:string,reply:Response,params:Row,mode:unknown,content:Query["content"],signal:AbortSignal,include?:Query["include"]){
  const compact=mode==="decision"||mode==="records";
  let v=compact?decisionView(method,reply,params):reply;
  if(include)v={...v,data:includeFields(method,v.data,include)};
  if(!content||reply.status!=="ok")return v;
  // Select definitions only from the fresh, authorized source page; estimate
  // available room from the actual rendering of the requested projection.
  const indexed=await enrich(method,reply,content,signal,compact?{...v,data:decisionTables(v.data)}:v);
  return {...v,data:{...v.data,content:indexed.data.content}};
}
function realQuery(q:Row):Query{
  const {method,op,tag,content,include,params,...flat}=q;
  return {method:method as string,op:op as string|undefined,tag:tag as string|undefined,
    params:record(params)?params:flat,include:include as Query["include"],content:content as Query["content"]};
}

// Keep a small set of *delivered* pages. An old view never replaces a fresh
// read, grants access, acknowledges an event or supplies a missing value.
export class Observations{
  private readonly saved=new Map<string,{epoch:number;items:Sample[];cost:number}>();
  private savedBytes=0;
  // New queries always read live. Only fragments of an oversized single
  // observation share a bounded snapshot, after a fresh binding check.
  private readonly pages=new Map<string,Page>();
  private continuation(args:Row,next:number,epoch:number,binding:Scope,clock?:Clock,detail?:Detail,offset?:number){
    const request={...args,from_index:next};
    if(binding.generation==null||binding.build==null||bytes(request)>READ_BUDGET*2||
       String(binding.player).startsWith("p0-")&&(binding.world==null||binding.control==null))return;
    const seen=new Set<Detail>();
    let cost=0;
    if(detail){seen.add(detail);cost=detail.cost;}
    // Several retryable cursors can point into a single immutable sample.
    // Keep the newest first and charge each sample only once.
    const now=Date.now();
    let kept=0;
    for(const [id,page] of [...this.pages].reverse()){
      const d=page.detail,add=d&&!seen.has(d)?d.cost:0;
      if(page.epoch!==epoch||kept>=31||cost+add>cacheBudget||d&&d.expires<=now){
        this.pages.delete(id);continue;
      }
      if(d)seen.add(d);
      cost+=add;kept++;
    }
    const token=randomUUID();
    this.pages.set(token,{request:structuredClone(request),epoch,binding,clock,detail,offset});
    return {...pick(args,scope),batch_cursor:token};
  }
  constructor(private readonly entries:Map<string,Entry>,private readonly epoch:()=>number){}
  private async sameBinding(who:Row,page:Page,ctx:PlayerReadContext){
    const status=this.entries.get("get_status");
    if(!status||ctx.signal.aborted)return false;
    const input=status.spec.inputSchema.safeParse(who);
    if(!input.success)return false;
    const answer=await status.handler(input.data,{...ctx,inspectRead:true});
    const live=answer.structuredContent;
    if(answer.isError||!live||live.status!=="ok"||ctx.signal.aborted||page.epoch!==this.epoch()||
       !matchesObserver(who,live))return false;
    const actual=readScope(live);
    return readScopeMatches(page.binding,actual)&&
      (page.binding.world==null||page.binding.world===actual.world)&&
      (page.binding.control==null||page.binding.control===actual.control);
  }
  private fragmentPage(args:Row,page:Page,d:Detail,offset:number){
    const {binding,epoch,clock}=page,mode=args.view??"decision";
    const parts=[];
    let size=bytes(d.meta),end=offset;
    while(end<d.parts.length){
      const piece=d.parts[end],raw=bytes(piece)+1;
      const width=mode==="records"?Math.max(raw,Buffer.byteLength(decisionRecords(piece,384,
        ["results",0,"fragments",end-offset]))+1):raw;
      if(size+width>READ_BUDGET-1800)break;
      size+=width;parts.push(piece);end++;
    }
    if(!parts.length)return problem("fragment_exceeds_budget_restart_with_filters");
    const done=end===d.parts.length,more=!done||d.more,next=done?d.index+1:d.index;
    const cursor=more?this.continuation(args,next,epoch,binding,clock,done?undefined:d,end):undefined;
    if(more&&!cursor)return problem("batch_cursor_unavailable_restart_with_filters");
    const view_token=done&&d.sample?this.remember(epoch,[d.sample]):undefined;
    const item={...d.meta,fragmented:true,fragment_offset:offset,detail_complete:done,fragments:parts};
    return layout(result({status:"ok",...(more?{next_batch:cursor,next_index:next}:{}),
      ...(view_token?{view_token}:{}),...batchHeader(pick(args,scope),binding,clock),
      ...(d.index?{from_index:d.index}:{}),results:[item]}),mode);
  }
  private remember(epoch:number,items:Sample[]){
    // A long game can rotate among dozens of filters between two reads.
    // Budget the delivered facts, not a tiny fixed number of MCP calls.
    const cost=bytes(items);
    for(const [id,old] of this.saved){
      if(old.epoch===epoch&&this.saved.size<1024&&this.savedBytes+cost<=cacheBudget)break;
      this.saved.delete(id);this.savedBytes-=old.cost;
    }
    if(cost>cacheBudget)return;
    const token=randomUUID();
    this.saved.set(token,{epoch,items:structuredClone(items),cost});this.savedBytes+=cost;
    return token;
  }
  wrap(method:string,entry:Entry):Entry{
    const {spec}=entry;
    const handler=method==="get_planet_build_options"?buildingRead(this.entries,entry.handler,this.epoch):entry.handler;
    if(method==="wait_for_update"){
      // A wake is already delivered and carries the original acknowledgment.
      // Optional drill-down must never replace, acknowledge or truncate it.
      return {spec:{...spec,inputSchema:spec.inputSchema.extend({
        decision_limit:z.number().int().min(0).max(6).optional().describe("After an L0 event, include this many linked decision reads when there is room. Does not select actions."),
        include_content:z.literal(true).optional(),view
      })},handler:async({decision_limit,include_content,view,...args},ctx)=>{
        view??=record(args.next_wait)?args.next_wait.view:undefined;
        const deliver=async()=>{
          const start=performance.now();
          const answer=await handler(args,ctx),v=answer.structuredContent;
          if(!decision_limit||answer.isError||!v||v.status!=="ok"||!record(v.data)||
              v.data.stop_requested||v.data.resync_required||!v.session_id||!v.player_id||
              !Array.isArray(v.data.attention_links)||ctx.signal.aborted)return answer;
          const d=v.data,links=d.attention_links as unknown[];
          const paired=v.player_id==="p0-"+v.session_id;
          const who={session_id:v.session_id,player_id:v.player_id,...(paired?{p0:true,country_id:v.country_id}:{})};
          const qs=links.slice(0,Number(decision_limit)).flatMap((link,i)=>{
            if(!record(link)||typeof link.tool!=="string"||!record(link.arguments)||
              !isDeepStrictEqual(who,pick(link.arguments,scope)))return [];
            const {op,...params}=cut(link.arguments,scope);
            return [{method:link.tool,op,tag:String(i),params,...(include_content?{content:{limit:4}}:{})}];
          });
          if(!qs.length||performance.now()-start>44000||bytes(v)>READ_BUDGET-1400)return answer;
          try{
            const follow=(await this.batch({...who,queries:qs,view:view==="records"?"records":"decision"},ctx,start+47000)).structuredContent;
            if(!follow||follow.status!=="ok"||follow.country_id!==v.country_id||
               follow.session_generation!=null&&d.session_generation!=null&&follow.session_generation!==d.session_generation||
               paired&&d.world_id!==follow.world_id||!Array.isArray(follow.results))return answer;
            const materials:Row[]=[];
            const body={...v,data:{...d,decision_reads:materials}};
            for(const r of follow.results){
              if(!record(r)||r.fragmented)continue;
              const link=links[Number(r.tag)];
              materials.push({...r,event_cursor:record(link)?link.event_cursor:undefined});
              if(bytes(body)>READ_BUDGET-160||view==="records"&&
                  Buffer.byteLength(decisionRecords(JSON.parse(JSON.stringify(body))))>READ_BUDGET-160){
                materials.pop();break;
              }
            }
            return materials.length?result(body):answer;
          }catch{return answer;}
        };
        const page=await deliver(),v=page.structuredContent;
        // Persist only the wire layout on an echoed continuation. Neither
        // the wait token nor an unacknowledged page is edited in the store.
        if(view==="records"&&v&&record(v.data)&&record(v.data.next_wait)){
          const withLayout={...v,data:{...v.data,next_wait:{...v.data.next_wait,view}}};
          if(bytes(withLayout)<=READ_BUDGET)return layout(result(withLayout,!!page.isError),view);
        }
        return layout(page,view);
      }};
    }
    if(method==="execute_batch"){
      const legacy=spec.inputSchema;
      const queries=legacy.shape.queries as z.ZodArray<z.AnyZodObject>;
      return {spec:{...spec,
        description:"Up to 8 bound reads. Prefer view=decision, queries=[{method,op?,tag?,params?,include?,content?}]. Omit queries with since_view for changes, refresh_view for live data or read_index for one tracked item. Non-atomic. Copy next_batch until done. For fragmented rows merge fragments by path under data, using offset for items or text. Only detail_complete ends the sample. mixed_dates means recheck before a write.",
        inputSchema:legacy.extend({queries:z.array(z.union([queries.element,query])).min(1).max(8).optional(),view,
          track:z.boolean().optional(),since_view:z.string().uuid().optional(),refresh_view:z.string().uuid().optional(),
          read_index:z.number().int().min(0).max(7).optional(),batch_cursor:z.string().uuid().optional(),
          from_index:z.number().int().min(0).max(7).optional()})},
        handler:async(args,ctx)=>{
          if(["view","track","since_view","refresh_view","read_index","from_index","batch_cursor"].every(k=>args[k]===undefined)&&legacy.safeParse(args).success)
            return handler(args,ctx);
          return this.batch(args,ctx);
        }};
    }
    if(!scopedRead(method,entry))return entry;
    const supportsBrief=Object.hasOwn(spec.inputSchema.shape,"brief");
    return {spec:{...spec,inputSchema:spec.inputSchema.extend({view,include_content:z.literal(true).optional(),
        ...(!supportsBrief?{brief:z.boolean().optional()}:{})})},
      handler:async({view,include_content,...args},ctx)=>{
        if(!supportsBrief){
          if(args.brief===true&&view===undefined)view="decision";
          delete args.brief;
        }
        // A transport preference alone must not expand a requested summary.
        // Full detail and definition lookup still need the original page.
        if(view==="full"||include_content)delete args.brief;
        const pair=!ctx.inspectRead&&combinedReads(method,cut(args,["brief"]));
        if(pair){
          const queries=include_content?pair.map(q=>({...q,content:{}})):pair;
          const request={...pick(args,scope),view:view??"decision",queries};
          const answer=await this.batch(request,ctx);
          const value=answer.structuredContent;
          if(value?.next_index!=null&&!value.next_batch)
            return layout(result({...value,next_batch:{...request,from_index:value.next_index}},!!answer.isError),request.view);
          return answer;
        }
        if(ctx.inspectRead||view!=="decision"&&view!=="records"&&!include_content)return handler(args,ctx);
        decisionPaging(method,args,view);
        const reply=await handler(args,{...ctx,inspectRead:true}),v=reply.structuredContent;
        if(!v||!record(v.data)||v.status!=="ok"||reply.isError)
          return v?layout(result(bounded(v),true),view):reply;
        const epoch=this.epoch();
        const rendered=await render(method,v as Response,args,view,include_content?{}:undefined,ctx.signal);
        const data=view==="decision"||view==="records"?decisionTables(important(cleanText(rendered.data) as Row)):rendered.data;
        const clock=observed(undefined,v as Response);
        const safe=bounded({...rendered,...(clock.mixedDates?{mixed_dates:true}:{}),
          ...(clock.mixed?{mixed_revisions:true}:{}),data});
        // Give direct compact reads the same lossless continuation as a
        // batch. Do not rerun the native query to recreate this observation.
        const who=pick(args,scope);
        if(record(safe.data)&&safe.data.budget_reason==="response_size_limit"&&
           !ctx.signal.aborted&&epoch===this.epoch()&&matchesObserver(who,v)){
          const meta={index:0,method,status:v.status,revision:v.revision,game_date:v.game_date};
          const detail=snapshot(cut(data,boundary),meta,0,false);
          const next_batch=detail&&this.continuation({...who,view},0,epoch,readScope(v),clock,detail,0);
          if(next_batch){
            const withCursor={...safe,data:{next_batch,...safe.data,
              hint:"Use execute_batch with next_batch for all fragments of this same observation."}};
            if(bytes(withCursor)<=READ_BUDGET)return layout(result(withCursor),view);
          }
        }
        return layout(result(safe),view);
      }};
  }
  private async batch(args:Row,ctx:PlayerReadContext,readUntil=Infinity){
    let resumed:Scope|undefined,clock:Clock|undefined;
    if(args.batch_cursor!==undefined){
      if(Object.keys(args).some(k=>!scope.includes(k)&&!["batch_cursor","view"].includes(k)))
        return problem("use_next_batch_alone");
      const page=this.pages.get(String(args.batch_cursor));
      if(!page||page.epoch!==this.epoch()||page.detail&&page.detail.expires<=Date.now()||
         !isDeepStrictEqual(pick(args,scope),pick(page.request,scope)))
        return problem("batch_cursor_expired_or_scope_changed",{hint:"Resend the original queries on the current binding."});
      resumed=page.binding;clock=page.clock;
      args={...page.request,...pick(args,["view"])};
      if(page.detail){
        if(!await this.sameBinding(pick(args,scope),page,ctx))return problem("batch_cursor_expired_or_scope_changed");
        return this.fragmentPage(args,page,page.detail,page.offset??0);
      }
    }
    const who=pick(args,scope);
    if((who.p0||who.country_id!==undefined)&&who.player_id!=="p0-"+who.session_id)return problem("p0_scope_required");
    if(args.refresh_view&&(args.queries||args.since_view)||args.read_index!=null&&args.queries)
      return problem("use_one_saved_view_without_queries");
    const start=Number(args.from_index??0),mode=args.view??"decision",track=!!(args.track||args.since_view||args.refresh_view);
    let epoch=this.epoch();
    const prior=this.saved.get(String(args.since_view??args.refresh_view));
    // A view token only recalls the filters of explicitly sampled reads.
    // Revalidate the caller and reissue them. Never replay cached facts or
    // let a token authorize a different empire, client, hold or save.
    let queries:Query[],saved:Sample[]|undefined;
    if(Array.isArray(args.queries))queries=args.queries.map(realQuery);
    else{
      if(!args.since_view&&!args.refresh_view)return problem("queries_or_saved_view_required");
      if(!prior||prior.epoch!==epoch||!prior.items.every(s=>isDeepStrictEqual(pick(s.key.input,scope),who)))
        return problem("view_unavailable_restart_queries");
      saved=prior.items.filter(s=>args.read_index==null||args.read_index===s.index);
      if(!saved.length)return problem("read_index_not_tracked",{indices:prior.items.map(s=>s.index)});
      queries=saved.map(({key,tag})=>({method:key.method,tag,params:cut(key.input,scope),include:key.include,content:key.content}));
    }
    if(start>=queries.length)return problem("from_index_out_of_range");
    const out:Row[]=[],reads:Source[]=[],save:Sample[]=[];
    let active:Scope|undefined,stop:string|undefined;
    const limit=READ_BUDGET-1400;
    let used=2;
    function append(item:Row){
      // Measure each row once. The result envelope is reserved above.
      const raw=bytes(item)+1;
      const width=mode==="records"&&raw<=limit?Math.max(raw,Buffer.byteLength(
        decisionRecords(item,384,["results",out.length]))+1):raw;
      if(used+width>limit){
        if(out.length)return false;
        if(record(item.data)||Array.isArray(item.changes))return false;
        const brief={...pick(item,["index","tag","method","revision","game_date","status"]),response_incomplete:true,
          reason:"item_exceeds_batch_budget",next:"Use this method directly with its filters, a smaller limit or get_status.inspect."};
        out.push(brief);used+=bytes(brief)+1;
      }else{
        used+=width;out.push(item);
      }
      return true;
    }
    for(let i=start;i<queries.length;i++){
      if(performance.now()>=readUntil)break;
      if(ctx.signal.aborted||this.epoch()!==epoch){stop=ctx.signal.aborted?"cancelled":"scope_changed";break;}
      const q=queries[i],call=resolveCall(q.method,q.op,q.params??{});
      const method="method" in call?call.method:q.method,item={index:i,tag:q.tag,method,...(saved?{source_index:saved[i].index}:{})};
      const invalid=(reason:string,extra:Row={})=>append({...item,status:"invalid_request",reason,...extra});
      if("reason" in call){if(!invalid(call.reason,{ops:call.ops}))break;continue;}
      const entry=this.entries.get(method);
      if(!scopedRead(method,entry)){if(!invalid("scoped_domain_read_required"))break;continue;}
      const {view:localView,include_content,...filters}=call.params;
      if(localView!==undefined||include_content!==undefined){
        if(!invalid("use_batch_view_and_query_content"))break;
        continue;
      }
      const parsed=entry.spec.inputSchema.safeParse({...filters,...who});
      if(!parsed.success){if(!invalid("read_fields_mismatch",{fields:invalidFields(parsed.error)}))break;continue;}
      const input=parsed.data as Row;
      decisionPaging(method,input,mode);
      // Preserve an explicitly requested legacy digest on this route. Any
      // selected fields or definition links must come from the full source.
      if(mode==="full"||q.include||q.content||(input.brief??args.brief)!==true)delete input.brief;
      else if(Object.hasOwn(entry.spec.inputSchema.shape,"brief"))input.brief=true;
      const existing=reads.find(r=>r.method===method&&isDeepStrictEqual(r.input,input));
      const key={method,input,mode:mode==="records"?"decision":mode,include:q.include,content:q.content};
      if(existing&&!out[existing.index-start]?.response_incomplete&&
        isDeepStrictEqual(q.content,queries[existing.index].content)&&isDeepStrictEqual(q.include,queries[existing.index].include)){
        if(!append({...item,status:"ok",same_as_index:existing.index,revision:existing.reply.revision,
          game_date:existing.reply.game_date}))break;
        continue;
      }
      let v=existing?.reply;
      if(!v){
        const answer=await entry.handler(input,{...ctx,inspectRead:true}),r=answer.structuredContent;
        if(!r||!record(r.data)||r.status!=="ok"||answer.isError){
          const status=String(r?.status??"read_failed"),d=record(r?.data)?r.data:{};
          if(!append({...item,status,...pick(d,["reason","hint","fields","message","next_receipt","operation_id"])}))break;
          if(statusErrors.has(status)){stop=status;break;}
          continue;
        }
        v=r as Response;
        reads.push({method,input,reply:v,index:i});
      }
      // Establishing the first verified binding can itself enter MP. No
      // earlier row may cross this fence, even on the first batch after load.
      if(!resumed&&!saved&&!active&&!out.length)epoch=this.epoch();
      const current=readScope(v);
      if(!matchesObserver(who,v)||active&&!readScopeMatches(active,current)||this.epoch()!==epoch||
          resumed&&!readScopeMatches(resumed,current)||
          saved&&(prior?.epoch!==epoch||!isDeepStrictEqual(saved[i].scope,current))){
        stop="scope_changed";break;
      }
      active={...current,world:current.world??active?.world,control:current.control??active?.control};
      const rendered=await render(method,v,input,mode,q.content,ctx.signal,q.include);
      if(ctx.signal.aborted||this.epoch()!==epoch){stop=ctx.signal.aborted?"cancelled":"scope_changed";break;}
      const data=cut(JSON.parse(JSON.stringify(cleanText(rendered.data))) as Row,boundary);
      const sample={scope:current,key,revision:v.revision,date:v.game_date,data,index:i,tag:q.tag};
      const before=args.since_view&&prior?.epoch===epoch?prior.items.find(s=>isDeepStrictEqual(s.key,key)):undefined;
      const canTrack=track&&current.generation!=null&&current.build!=null&&Number.isSafeInteger(v.revision)&&
        !data.resync_required&&!data.history_gap&&data.requires_confirmation!==true&&
        (!String(who.player_id).startsWith("p0-")||current.world!=null&&current.control!=null);
      const value=mode==="full"?{data}:delta(canTrack?before:undefined,sample);
      if(mode!=="full"&&who.p0===true&&"data" in value&&record(value.data))
        value.data=sharePairedRead(value.data,out);
      const row={...item,status:v.status,revision:v.revision,game_date:v.game_date,
        ...(args.since_view&&(!before||!canTrack)?{reset:"baseline_unavailable"}:{}),
        ...(pageIncomplete(data)?{partial:true}:{}),...value};
      const trackable=canTrack&&mode!=="full"&&bytes(sample)<READ_BUDGET*4;
      if(!append(row)){
        if(out.length)break;
        // Never trim a sparse native page by array index. A fragment path
        // is relative to the original projected data, including all cursors.
        const {data:payload,changes:edits,base_revision,...meta}=row as Row;
        // A compressed client cannot safely apply part of a patch. Send
        // the whole new projection as one paginated baseline instead.
        if(edits)meta.reset="large_delta_full_sample";
        if(active.build==null||active.generation==null)
          return problem("batch_sample_unavailable_restart_with_filters",{index:i,method});
        const detail=snapshot(record(payload)?payload:decisionTables(important(data)),meta,i,i+1<queries.length,
          trackable?sample:undefined);
        if(!detail)return problem("batch_sample_exceeds_cache_restart_with_filters",{index:i,method});
        return this.fragmentPage(args,{request:args,binding:active,clock:observed(clock,v),epoch},detail,0);
      }
      clock=observed(clock,v);
      if(trackable&&out.at(-1)===row)save.push(sample);
    }
    const view_token=save.length&&!stop&&this.epoch()===epoch?this.remember(epoch,save):undefined;
    const next=start+out.length,more=next<queries.length;
    const next_batch=more&&!stop&&active&&this.epoch()===epoch?this.continuation(args,next,epoch,active,clock):undefined;
    // Put recovery handles in the compressed head, before large samples.
    const reply={status:stop??"ok",...(more?{next_batch,next_index:next}:{}),view_token,...batchHeader(who,active,clock),
      ...(view_token&&save.length!==out.length?{tracked_indices:save.map(s=>s.index)}:{}),
      ...(start?{from_index:start}:{}),results:out};
    return layout(result(reply,!!stop),mode);
  }
}
