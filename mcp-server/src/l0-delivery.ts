// One ledger per bound stdio consumer. The ordered queue retains the raw
// decision evidence through implicit acknowledgement, including sparse pages.
import {PipeError} from "./pipe-client.js";
import type {Response} from "./protocol.js";

type Row=Record<string,unknown>;
export type Edge=Row & {event:string;event_cursor:number};
type Item={edge:Edge;bytes:number;at:number;archive:boolean};
type Gap={from:number;to:number;critical_lost_through:number|null;recovered_critical_count:number;reason:string};
type Group={body:Row;items:Item[];pulse:boolean;size:number};
type Issued={cursor:number;revision:number;page:Row;items:Set<Item>;gaps:number};
const bytes=(v:unknown)=>Buffer.byteLength(JSON.stringify(v));
const uint=(x:unknown):x is number=>Number.isSafeInteger(x) && Number(x)>=0;
const limit=768, byteLimit=3*1024*1024, eventBudget=1350;
const invalid=(detail:string):never=>{throw new PipeError("invalid_pipe_response",detail);};
const pulse=(e:Edge)=>e.event==="strategic_heartbeat" || e.event==="tactical_heartbeat";
function day(date:unknown) {
  const m=typeof date==="string" && /^(\d{4,6})\.(0[1-9]|1[0-2])\.(0[1-9]|[12]\d|30)$/u.exec(date);
  return m ? Number(m[1])*360+(Number(m[2])-1)*30+Number(m[3])-1 : null;
}
// Game-date arithmetic only. Callers observe the native date; this never
// converts a date into a wall-clock instruction, pause change or speed change.
export function gameDay(date:unknown){return day(date);}
// Only the native clock flags confirm a stall. The local unchanged-date
// heuristic in LiteRuntime is an observation hint, not native stall evidence.
export function nativeClockStalled(d:Record<string,unknown>){
  return d.game_clock_stalled===true||d.game_clock_status==="stalled";
}
export type DeadlineCause="reached"|"attention"|"paused"|"date_stalled"|"timeout"|"resync_required"|"stop_requested"|"date_unavailable";
// Evidence of an observation-only game-date deadline. `met` is always derived
// from the observed date, independent of whatever wake reason was reported.
export function deadlineEvidence(until:string,started:unknown,observed:unknown,cause:DeadlineCause,extra:Record<string,unknown>={}){
  const a=day(started),b=day(observed),target=day(until);
  const met=b!==null&&target!==null&&b>=target;
  return {until_game_date:until,started_game_date:a===null?null:started as string,
    observed_game_date:b===null?null:observed as string,elapsed_game_days:a===null||b===null||b<a?null:b-a,
    ...(a!==null&&b!==null&&b<a?{date_rewound:true}:{}),
    met,cause:met?"reached":cause,...extra};
}
export function latency(start:unknown,end:unknown,sameGeneration=true,rewind=false) {
  const a=day(start),b=day(end);
  const reason=!sameGeneration?"generation_changed":rewind?"date_rewound":
    a===null?"missing_or_invalid_event_date":b===null?"missing_or_invalid_response_date":b<a?"date_rewound":null;
  return {delivery_latency_game_days:reason===null?b!-a!:null,latency_reason:reason};
}

export class Delivery {
  head:number;
  collected:number;
  confirmed:number;
  revision:number;
  private items:Item[]=[];
  private gaps:Gap[]=[];
  private issued?:Issued;
  private size=0;
  private pressure=false;
  private peak=0;
  private duplicates=0;
  private filtered=0;
  private states=new Map<string,{count:number;first:unknown;last:unknown}>();
  private lastPage:Row[]=[];
  private stateRanges?:Row;
  private date?:number;
  private rewind=false;
  private loss:number|null=null;
  private unknownStart:boolean;
  private baselineUnverified:boolean;
  private lastBatch?:Row;
  constructor(cursor:number,revision:number,private readonly now:()=>number,
    private readonly keep:(event:Edge)=>boolean,private readonly compact:(event:Edge)=>Row,
    resumed=false) {
    this.head=this.collected=this.confirmed=cursor;
    this.revision=revision;
    this.unknownStart=this.baselineUnverified=resumed;
  }
  get returned(){return this.issued?.cursor??this.confirmed;}
  get pending(){return !!(this.items.length || this.gaps.length || this.issued);}
  // Under an explicit observation condition, keep heartbeats in the same
  // unacknowledged queue until a decision, deadline or queue pressure. They
  // remain independently visible if the caller explicitly requested them.
  wakePending(match?:(edge:Edge)=>boolean){
    return !!(this.issued||this.gaps.length||this.full||
      this.items.some(({edge})=>!pulse(edge)||match?.(edge)));
  }
  get full(){return this.pressure || this.items.length+this.gaps.length>=limit || this.size>=byteLimit;}
  get retry(){return this.issued;}
  get gapEnd(){return this.gaps.at(-1)?.to;}
  // Match the exact raw occurrences selected for this page. A legitimate
  // late field can be omitted by compact projection or the byte budget.
  matchedCursors(match:(edge:Edge)=>boolean){
    if(!this.issued)return undefined;
    return [...this.issued.items].filter(i=>match(i.edge)).map(i=>i.edge.event_cursor);
  }
  acknowledge(cursor:number,revision:number) {
    const sent=this.issued;
    if(!sent || sent.cursor!==cursor || sent.revision!==revision) return;
    this.items=this.items.filter(i=>{
      if(!sent.items.has(i))return true;
      this.size-=i.bytes;
      return false;
    });
    this.gaps.splice(0,sent.gaps);
    this.confirmed=sent.cursor;
    this.baselineUnverified=false;
    this.issued=undefined;
    this.pressure=false;
  }
  private lastStateDate:unknown;
  private skip(e:Edge) {
    this.filtered++;
    const name=this.states.has(e.event) || (this.states.size<8 && e.event.length<=48)?e.event:"other";
    const date=day(e.game_date)===null?null:e.game_date;
    const tally=this.states.get(name)??{count:0,first:date,last:date};
    tally.count++;tally.last=this.lastStateDate=date;
    this.states.set(name,tally);
  }
  sampleDate(value:unknown) {
    const current=day(value);
    if(current!==null) {
      if(this.date!==undefined && current<this.date)this.rewind=true;
      this.date=current;
    }
  }
  // Validate an entire DLL page before modifying the ledger. At high water
  // stop BEFORE the first unretained fact and re-read it after confirmation.
  collect(r:Response,validate:(x:unknown)=>x is Edge,capture?:(e:Edge)=>boolean) {
    const d=r.data,from=this.collected,end=d.event_cursor;
    if(!uint(end) || end<this.head || r.revision<this.revision)
      throw new PipeError("session_changed","Journal head or revision moved backwards.");
    const archive=d.resync_required===true || d.wake_reason==="resync_required";
    const through=archive?d.recovery_through:end;
    const rows=archive?d.recovered_critical:d.events;
    if(!uint(through) || !Array.isArray(rows) || rows.length>(archive?64:128) ||
       (archive && (through<=from || through>=end)) ||
       (d.critical_lost_through!=null && (!uint(d.critical_lost_through) || d.critical_lost_through>through)))
      return invalid("Unverified journal range. No cursor advanced.");
    const valid:Edge[]=[];
    let at=from;
    for(const e of rows) {
      if(!validate(e) || e.event==="session_changed") throw new PipeError("session_changed","Event scope changed.");
      if(e.event_cursor<=at) {
        if(e.event_cursor===at && valid.length && JSON.stringify(valid.at(-1))===JSON.stringify(e)){this.duplicates++;continue;}
        return invalid("Conflicting or unordered event occurrence.");
      }
      if(e.event_cursor>through || (archive?e.critical!==true:e.event_cursor!==at+1))return invalid("Invalid journal sequence.");
      at=e.event_cursor;valid.push(e);
    }
    if(!archive && at!==through)return invalid("Incomplete ring suffix.");
    this.sampleDate(r.game_date);
    this.head=end;
    this.revision=r.revision;
    if(this.full)return;
    const now=this.now();
    let taken=0,stop=through;
    for(const edge of valid) {
      if(!this.keep(edge)&&!capture?.(edge)){this.skip(edge);continue;}
      const n=bytes(edge);
      if(this.items.length+this.gaps.length+Number(archive)>=limit || this.size+n>byteLimit) {
        stop=edge.event_cursor-1;this.pressure=true;break;
      }
      this.items.push({edge,at:now,bytes:n,archive});
      this.size+=n;taken++;
    }
    if(archive && stop>from) {
      const lost=uint(d.critical_lost_through)?d.critical_lost_through:null;
      this.loss=lost??this.loss;
      const prior=this.gaps.at(-1);
      if(prior && prior.to===from && this.gaps.length>(this.issued?.gaps??0)){
        prior.to=stop;prior.recovered_critical_count+=taken;
        prior.critical_lost_through=lost??prior.critical_lost_through;
      } else this.gaps.push({from:from+1,to:stop,critical_lost_through:lost,
        recovered_critical_count:taken,reason:"ring_overwritten"});
    }
    this.collected=stop;
    this.peak=Math.max(this.peak,this.items.length);
  }
  private groups() {
    const groups:Group[]=[];
    let beat:Group|undefined;
    for(const item of this.items) {
      const e=item.edge,isPulse=pulse(e);
      const existing=isPulse && beat?.body.event===e.event && beat.body.interval_days===e.interval_days &&
        beat.items.length<32 && beat;
      if(existing) {
        existing.items.push(item);
        Object.assign(existing.body,{count:existing.items.length,through_cursor:e.event_cursor,through_date:e.game_date??null,
          event_cursors:existing.items.map(i=>i.edge.event_cursor)});
        existing.size=bytes(existing.body);
      } else {
        const body:Row={...this.compact(e),game_date:e.game_date??null,
          ...(typeof e.event==="string"&&e.event.startsWith("attention_")?{attention_source:e.source}:{}),
          source:item.archive?"critical_archive":"ring"};
        if(bytes(body)>eventBudget) {
          for(const field of ["last_replacement","reason","from","to"]) delete body[field];
          body.detail_omitted=body.readback_required=true;
        }
        if(bytes(body)>eventBudget)return invalid("Single event exceeds L0 budget.");
        const g={body,items:[item],pulse:isPulse,size:bytes(body)};
        if(isPulse)beat=g;
        else beat=undefined;
        groups.push(g);
      }
    }
    return groups;
  }
  // Each page includes the oldest outstanding occurrence for progress. When
  // history is stale, reserve space for current decisions, then fill FIFO.
  // Holes stay in items until a later page. A maximum ID is never an ACK.
  page(date:unknown,revision:number,match?:(edge:Edge)=>boolean) {
    if(this.issued)return this.issued.page;
    const groups=this.groups(),chosen=new Set<Group>();
    let remaining=eventBudget;
    const add=(g:Group)=>{
      if(!chosen.has(g) && g.size<=remaining) {chosen.add(g);remaining-=g.size;}
    };
    if(groups.length) {
      add(groups[0]);
      if(match)for(const g of groups)if(match(g.items[0].edge))add(g);
      const age=latency(groups[0].body.game_date,date).delivery_latency_game_days;
      if(this.gaps.length || groups.length>32 || (age??0)>30 ||
        groups.some(g=>g.items[0].at>groups[0].items[0].at)) {
        for(let i=groups.length-1;i>0 && remaining>80;i--)if(!groups[i].pulse)add(groups[i]);
      }
      for(const g of groups)add(g);
    }
    const selected=new Set<Item>();
    const events:Row[]=[];
    const now=this.now();
    const metrics:Row[]=[];
    for(const g of groups)if(chosen.has(g)) {
      events.push(g.body);
      for(const i of g.items)selected.add(i);
      const first=g.items[0];
      metrics.push({event_cursor:first.edge.event_cursor,...latency(first.edge.game_date,date,true,this.rewind),
        collection_to_response_ms:Math.floor(now-first.at)});
    }
    const hole=this.items.find(i=>!selected.has(i));
    const gaps=this.gaps.slice(0,4).map(g=>({...g,count:g.to-g.from+1}));
    const next=Math.min(hole?.edge.event_cursor??Infinity,this.gaps[gaps.length]?.from??Infinity);
    const cursor=Number.isFinite(next)?next-1:this.collected;
    const page:Row={events,event_cursor:cursor,continue_from_cursor:cursor,
      has_more_events:cursor<this.head || chosen.size<groups.length,
      aggregated_count:this.filtered+selected.size-events.length,duplicates_filtered:this.duplicates,
      ...(this.states.size?{aggregated_states:Object.fromEntries(Array.from(this.states,([type,s])=>[type,s.count])),
        state_dates:[this.states.values().next().value!.first,this.lastStateDate]}:{}),
      ...(gaps.length?{history_gap:gaps[0],...(gaps.length>1?{history_gaps:gaps}:{})}:{}),
      ...(this.unknownStart?{history_before_cursor_unverified:this.confirmed}:{}),
      ...(this.full?{buffer_backpressure:true}:{})};
    if(bytes(page)>8192)return invalid("Unbounded L0 metadata.");
    if(metrics.length) {
      this.lastPage=metrics;
      this.lastBatch={response_game_date:date,events:metrics};
    }
    if(cursor>this.confirmed)this.issued={page,cursor,revision,items:selected,gaps:gaps.length};
    this.filtered=this.duplicates=0;
    if(this.states.size)this.stateRanges=Object.fromEntries(this.states);
    this.states.clear();
    this.unknownStart=false;
    return page;
  }
  diagnostics(observed:unknown) {
    const head=uint(observed)?Math.max(this.head,observed):this.head;
    const last=this.lastPage.at(-1);
    return {production_cursor:head,collected_cursor:this.collected,returned_cursor:this.returned,
      confirmed_cursor:this.baselineUnverified?null:this.confirmed,pending_records:this.items.length-(this.issued?.items.size??0),
      unconfirmed_records:this.issued?.items.size??0,uncollected_positions:head-this.collected,
      backlog_records:this.items.length,peak_backlog_records:this.peak,buffer_event_bytes:this.size,
      buffer_backpressure:this.full,critical_lost_through:this.loss,
      delivery_latency_game_days:last?.delivery_latency_game_days??null,
      latency_reason:last?last.latency_reason:"no_event_returned",
      collection_to_response_ms:last?.collection_to_response_ms??null,last_first_return:this.lastBatch??null,latest_state_ranges:this.stateRanges??null};
  }
}
