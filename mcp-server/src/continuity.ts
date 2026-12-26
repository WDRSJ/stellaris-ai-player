import {createHmac,randomUUID,timingSafeEqual} from "node:crypto";
import {existsSync,mkdirSync,readFileSync,renameSync,writeFileSync} from "node:fs";
import {join} from "node:path";
import {fileURLToPath} from "node:url";
import {buildId, multiplayer, type Response} from "./protocol.js";
import {continueObservation,type WatchInput} from "./wait-watch.js";

type Pair={since_revision:number;event_cursor:number};
type Scope={session_id:string;player_id:string;generation:string;country_id:number};
type WaitStream="l0"|"legacy"|"p0";
// `until_game_date` is an observation-only deadline supplied per call. It is
// never part of the token pair, never acknowledged, and starts no write.
export type WaitInput=Pair&{session_id:string;player_id:string;level?:"L0";timeout_ms:number;until_game_date?:string;watch?:WatchInput};
type Page={status:string;data:Record<string,unknown>;revision?:number;session_id?:string|null;player_id?:string|null;country_id?:number|null};
type Delivery={base:Pair;sent?:Pair;page?:Page;watch?:WatchInput;
  pending_confirmation?:{pair:Pair;confirmation_ms:number}};
// Local query hints only. Neither an order result nor a right to control C
// can be recovered from disk. Both must come from the current DLL.
export type P0Scope={session_id:string;player_id:string;country_id:number;world_id:string};
type Stop={hold:string;release:string;version:number};
type Scan={stage:"tech"|"build";offset:number;idle_offset?:number;planet_id?:number;option_offset?:number};
type P0Hints={scope:P0Scope;hold?:string;orders:Record<string,string>;delivery?:Delivery;stop?:Stop;scan?:{hold:string;cursor:Scan}};
type Handback={id:string;sent:boolean;confirmed:boolean};
type Checkpoint={consumer:string;scope?:Scope;streams:Record<string,Delivery>;p0?:P0Hints;strategy?:boolean;handback?:Handback};
// This history is never read as a live grant, checkpoint, or instruction.
// It preserves only the last observed facts for a few previous empires.
type PriorWorld={scope:P0Scope;operations:string[];last_pair?:Pair;last_events?:unknown[]};
function sameWorld(a:P0Scope,b:P0Scope){
  return a.session_id===b.session_id && a.player_id===b.player_id &&
    a.country_id===b.country_id && a.world_id===b.world_id;
}
function validHints(h:P0Hints){
  const s=h?.scope;
  return s && typeof s.session_id==="string" && s.player_id==="p0-"+s.session_id &&
    Number.isSafeInteger(s.country_id) && typeof s.world_id==="string" && s.world_id &&
    (h.hold===undefined||typeof h.hold==="string"&&h.hold.length>0&&h.hold.length<=96)&&
    (!h.delivery||(valid(h.delivery.base)&&(!h.delivery.sent||valid(h.delivery.sent))&&
      (!h.delivery.page||(h.delivery.sent&&h.delivery.page.session_id===s.session_id&&
        h.delivery.page.player_id===s.player_id&&h.delivery.page.country_id===s.country_id&&
        h.delivery.page.data?.world_id===s.world_id&&h.delivery.page.revision===h.delivery.sent.since_revision&&
        h.delivery.page.data.continue_from_cursor===h.delivery.sent.event_cursor))&&
      (!h.delivery.pending_confirmation||(valid(h.delivery.pending_confirmation.pair)&&
        Number.isFinite(h.delivery.pending_confirmation.confirmation_ms)))))&&
    h.orders && typeof h.orders==="object" && !Array.isArray(h.orders) &&
    Object.entries(h.orders).every(([k,v])=>/^[A-Za-z0-9_.-]{1,64}$/.test(k)&&typeof v==="string");
}
function eq(a:Pair,b:Pair){return a.since_revision===b.since_revision && a.event_cursor===b.event_cursor;}
function valid(p:Pair){return p && Number.isSafeInteger(p.event_cursor)&&p.event_cursor>=0&&Number.isSafeInteger(p.since_revision)&&p.since_revision>=0;}
// The file lives outside dist and is never part of a shared package. An
// unrecognized or torn checkpoint cannot be used to recover an authorization.
export class Continuity {
  get orderDirectory(){return join(this.dir,"order-batches");}
  private state:Checkpoint={consumer:randomUUID(),streams:{}};
  private file:string;
  private loaded=false;
  private resumed=false;
  private stopEpoch=0;
  constructor(private dir=fileURLToPath(new URL("../../logs/local-m56/",import.meta.url))){
    this.file=join(dir,"consumer.json");
    try{
      const legacy=fileURLToPath(new URL("../../local-m56/consumer.json",import.meta.url));
      const file=arguments.length===0&&!existsSync(this.file)?legacy:this.file;
      const v=JSON.parse(readFileSync(file,"utf8"));
      if(/^[a-f0-9-]{36}$/.test(v.consumer)&&v.streams&&typeof v.streams==="object" &&
         Object.values(v.streams as Record<string,Delivery>).every(d=>valid(d.base)&&(!d.sent||valid(d.sent))&&
           (!d.pending_confirmation||valid(d.pending_confirmation.pair)&&Number.isFinite(d.pending_confirmation.confirmation_ms))))
        this.state=v;
    }catch{ /* no previous claim */ }
    for(const stream of Object.values(this.state.streams)){
      const {sent,page}=stream,s=this.state.scope;
      if(sent&&(!s||!page||page.session_id!==s.session_id||page.player_id!==s.player_id||
          (page.country_id!=null&&page.country_id!==s.country_id)||
          (page.data?.session_generation!=null&&String(page.data.session_generation)!==s.generation)||
          page.revision!==sent.since_revision||page.data?.continue_from_cursor!==sent.event_cursor)){
        delete stream.sent;
        delete stream.page;
      }
    }
    if(this.state.p0&&!validHints(this.state.p0))delete this.state.p0;
    const handback=this.state.handback;
    if(handback&&(!this.state.scope||typeof handback.id!=="string"||!/^[A-Za-z0-9_.-]{1,64}$/u.test(handback.id)||
       typeof handback.sent!=="boolean"||typeof handback.confirmed!=="boolean"))delete this.state.handback;
  }
  private archiveP0(h=this.state.p0){
    if(!h)return;
    try{
      mkdirSync(this.dir,{recursive:true});
      const file=join(this.dir,"p0-history.json");
      let history:PriorWorld[]=[];
      if(existsSync(file)){
        const records=JSON.parse(readFileSync(file,"utf8"));
        if(!Array.isArray(records))return;
        history=records.filter(item=>item?.scope&&!sameWorld(h.scope,item.scope)).slice(-7);
      }
      const events=h.delivery?.page?.data.events;
      history.push({scope:h.scope,operations:Object.keys(h.orders).slice(-128),
        last_pair:h.delivery?.base,last_events:Array.isArray(events)?events.slice(-16):undefined});
      const tmp=file+"."+process.pid+".tmp";
      writeFileSync(tmp,JSON.stringify(history),{mode:0o600,flush:true});
      renameSync(tmp,file);
    }catch{/* local history is optional and never blocks an explicit release */}
  }
  private save(){
    mkdirSync(this.dir,{recursive:true});
    const tmp=this.file+"."+process.pid+".tmp";
    writeFileSync(tmp,JSON.stringify(this.state),{mode:0o600,flush:true});
    renameSync(tmp,this.file);
  }
  private token(scope:Scope|P0Scope,stream:WaitStream,pair:Pair){
    const position=`${stream}.${pair.since_revision.toString(36)}.${pair.event_cursor.toString(36)}`;
    const world="world_id" in scope?scope.world_id:scope.generation;
    const tag=createHmac("sha256",this.state.consumer)
      .update(JSON.stringify([scope.session_id,scope.player_id,scope.country_id,world,position,...(stream==="p0"?[this.state.p0?.hold]:[])]))
      .digest("base64url").slice(0,22);
    return `${position}.${tag}`;
  }
  resolveWaitToken(token:string,timeout_ms?:number):WaitInput|undefined{
    const fields=/^(l0|legacy|p0)\.([a-z0-9]{1,11})\.([a-z0-9]{1,11})\.([a-zA-Z0-9_-]{22})$/u.exec(token);
    if(!fields)return;
    const stream=fields[1] as WaitStream;
    const scope=stream==="p0"?this.state.p0?.scope:this.state.scope;
    const pair={since_revision:parseInt(fields[2],36),event_cursor:parseInt(fields[3],36)};
    if(!scope||!valid(pair))return;
    const expected=this.token(scope,stream,pair);
    if(expected.length!==token.length||!timingSafeEqual(Buffer.from(expected),Buffer.from(token)))return;
    const delivery=stream==="p0"?this.state.p0?.delivery:this.state.streams[stream==="l0"?"L0":"legacy"];
    const draining=delivery?.sent&&eq(delivery.sent,pair)&&delivery.page?.data.has_more_events===true;
    return {...pair,session_id:scope.session_id,player_id:scope.player_id,timeout_ms:timeout_ms??(draining?1000:45000),
      level:stream==="legacy"?undefined:"L0"};
  }
  private waitAction(scope:Scope|P0Scope,stream:WaitStream,pair:Pair,hasMore=false){
    return {wait_token:this.token(scope,stream,pair),timeout_ms:hasMore?1000:45000};
  }
  private withWait(page:Page,scope:Scope|P0Scope,stream:WaitStream,pair:Pair){
    return {...page,data:{...page.data,next_wait:this.waitAction(scope,stream,pair,page.data.has_more_events===true)}};
  }
  soloStart(session?:string|null,player?:string|null){
    const pair=this.soloPair(session,player);
    if(pair&&this.state.scope&&!this.state.handback)return this.waitAction(this.state.scope,"l0",pair);
  }
  p0Start(scope:P0Scope,pair:unknown,hold:unknown){
    const hints=this.state.p0;
    if(hints&&typeof hold==="string"&&hints.hold===hold&&sameWorld(hints.scope,scope)&&hints.stop?.hold!==hold&&pair&&typeof pair==="object"&&valid(pair as Pair))
      return this.waitAction(scope,"p0",hints.delivery?.base??pair as Pair);
  }
  // A desktop can start before another instance binds this save. Only an
  // explicit observation of the exact current AI can refresh stale hints.
  // A second native get_session must still resume the disconnected writer.
  refreshForObservation(r:Response,country:unknown){
    if(r.status!=="ok"||r.data.build_id!==buildId||r.data.is_multiplayer!==false||
       r.data.is_human_controlled!==false||r.data.writes_allowed!==false||
       !r.session_id||!r.player_id||country==null||r.country_id!==country||
       this.matches(r.session_id,r.player_id)||this.loaded||
       (this.state.handback&&!this.state.handback.confirmed))return false;
    const disk=new Continuity(this.dir).state;
    const s=disk.scope;
    if(!s||s.session_id!==r.session_id||s.player_id!==r.player_id||
       s.country_id!==country||s.generation!==String(r.data.session_generation)||
       !disk.streams.L0||disk.p0||disk.handback&&!disk.handback.confirmed||
       (this.state.scope&&disk.consumer!==this.state.consumer))return false;
    this.state=disk;
    this.resumed=false;
    this.stopEpoch++;
    return true;
  }
  envelope(method:string){
    if(method==="observe_empire")return {consumer_id:this.state.consumer};
    if(method==="get_session"&&this.state.scope)return {consumer_id:this.state.consumer,resume_scope:this.state.scope};
    return {};
  }
  // A handback is a veto on ordinary writes, never a stored authorization.
  // Invalidate even requests which are already waiting on a writer preflight.
  get stopGeneration(){return this.stopEpoch;}
  soloPair(session?:string|null,player?:string|null){
    if(!session||!player||!this.matches(session,player))return;
    return this.state.streams.L0?.base;
  }
  private matches(session?:string,player?:string){
    const s=this.state.scope;
    return !!s&&s.session_id===session&&s.player_id===player;
  }
  handback(session?:string,player?:string){
    return this.matches(session,player)?this.state.handback:undefined;
  }
  requestStop(session:string,player:string,id:string){
    if(!this.matches(session,player)||(!this.state.strategy&&!this.state.handback))return;
    ++this.stopEpoch;
    const stop=this.state.handback??={id,sent:false,confirmed:false};
    try{this.save();}catch{/* retain the in-process veto even if the disk is full */}
    return stop;
  }
  markHandback(session:string,player:string,id:string,confirmed=false){
    const stop=this.handback(session,player);
    if(!stop||stop.id!==id)return false;
    stop.sent=true;
    stop.confirmed||=confirmed;
    try{this.save();return true;}catch{return false;}
  }
  beginSegment(session:string,player:string){
    if(!this.matches(session,player))return;
    this.state.strategy=true;
    delete this.state.handback;
    try{this.save();}catch{/* the DLL still checks the live binding */}
  }
  p0Original(scope:P0Scope,id:string){
    const h=this.state.p0;
    return h && sameWorld(h.scope,scope) && Object.hasOwn(h.orders,id)?h.orders[id]:undefined;
  }
  p0References(scope:P0Scope,before?:string){
    const h=this.state.p0;
    const keys=h && sameWorld(h.scope,scope)?Object.keys(h.orders):[];
    const index=before?keys.indexOf(before):-1;
    const end=index<0?keys.length:index;
    const ids=keys.slice(Math.max(0,end-16),end);
    // An ID is only a lookup key. The caller must check the live DLL for
    // each receipt. Querying the first ID also exposes the previous page.
    return {reconcile_ids:ids,reconcile_before:end>ids.length?ids[0]:undefined};
  }
  p0Operations(scope:P0Scope){
    return this.p0References(scope).reconcile_ids;
  }
  // A cursor is a read location only. Never persist a quote or a command
  // for submission. Resuming always reads the live page and checks eligibility.
  p0Scan(scope:P0Scope,hold:string){
    const h=this.state.p0;
    if(!h||!sameWorld(h.scope,scope)||h.scan?.hold!==hold||h.stop?.hold===hold)return;
    const v=h.scan.cursor;
    const offset=(k:number)=>Number.isSafeInteger(k)&&k>=0&&k<=0x100000;
    if(!v||!offset(v.offset))return;
    if(v.stage==="tech"&&(v.idle_offset===undefined||offset(v.idle_offset)))
      return {stage:v.stage,offset:v.offset,idle_offset:v.idle_offset};
    if(v.stage==="build"&&(v.planet_id===undefined||Number.isSafeInteger(v.planet_id))&&
       (v.option_offset===undefined||offset(v.option_offset)))
      return {stage:v.stage,offset:v.offset,planet_id:v.planet_id,option_offset:v.option_offset};
  }
  saveP0Scan(scope:P0Scope,hold:string,cursor:Scan){
    const h=this.state.p0;
    if(!h||!sameWorld(h.scope,scope)||h.stop?.hold===hold||!Object.hasOwn(h.orders,hold))return false;
    h.scan={hold,cursor};
    try{this.save();return true;}catch{return false;}
  }
  // A saved stop is only a veto. It never confers ownership or starts a task.
  p0Stop(scope:P0Scope,hold:unknown){
    const h=this.state.p0;
    return h&&sameWorld(h.scope,scope)&&h.stop?.hold===hold?h.stop:undefined;
  }
  stopP0(scope:P0Scope,stop:Stop){
    const prev=this.state.p0;
    if(prev&&!sameWorld(prev.scope,scope))this.archiveP0(prev);
    const h=prev&&sameWorld(prev.scope,scope)?prev:{scope,orders:{}};
    this.state.p0={...h,stop};
    // Keep the veto in memory even on a write error. A failed disk must
    // never disable explicit handback on the original game connection.
    try{this.save();return true;}catch{return false;}
  }
  // Save before the first send. A lost response, shutdown or a second
  // request with this id must subsequently use get_control_state only.
  rememberP0(scope:P0Scope,id:string,request:string,newHold=false){
    const h=this.state.p0;
    const orders=h&&sameWorld(h.scope,scope)?h.orders:{};
    if(Object.hasOwn(orders,id))return false;
    if(h&&(newHold||!sameWorld(h.scope,scope)))this.archiveP0(h);
    this.state.p0={scope,hold:newHold?id:h&&sameWorld(h.scope,scope)?h.hold:undefined,orders:{...orders,[id]:request},
      stop:h&&sameWorld(h.scope,scope)?h.stop:undefined,
      delivery:!newHold&&h&&sameWorld(h.scope,scope)?h.delivery:undefined};
    try{this.save();}catch(e){this.state.p0=h;throw e;}
    return true;
  }
  async p0Wait(scope:P0Scope,input:Pair&{watch?:WatchInput},read:()=>Promise<Page>,hold?:unknown,
               live?:{connected:boolean;releasing:boolean}):Promise<Page>{
    const h=this.state.p0;
    const stopped=()=>!!live?.releasing||!!this.p0Stop(scope,hold);
    const error=(why:string,resume?:Pair,advanced=false,confirmationMs:number|null=null,confirmedCursor?:number):Page=>({status:"resync_required",session_id:scope.session_id,player_id:scope.player_id,
      data:{reason:why,writes_allowed:false,confirmation_advanced:advanced,events:[],resume_pair:resume,
        ...(advanced?{confirmed_cursor:confirmedCursor??resume?.event_cursor,confirmation_ms:confirmationMs}:{}),
        next_wait:resume&&!stopped()?this.waitAction(scope,"p0",resume):undefined,
        hint:resume?"按 next_wait 重读已确认位置。":"重新读取当前战局和授权原单，再建立 L0 起点。"}});
    if(!h||!sameWorld(h.scope,scope)||!valid(input))return error("consumer_scope_mismatch");
    if(typeof hold!=="string"||!hold||h.hold!==hold)return error("consumer_hold_mismatch");
    const d=h.delivery;
    const ack=!!(d?.sent&&eq(d.sent,input));
    const prior=d?.pending_confirmation&&valid(d.pending_confirmation.pair)?d.pending_confirmation:undefined;
    const pending=prior&&d&&eq(prior.pair,d.base)?prior:undefined;
    const replay=(delivery:Delivery)=>{
      if(!delivery.page||!delivery.sent)return;
      const page:Page={...delivery.page,data:{...delivery.page.data,goal_next:undefined,response_retry:true,
        writes_allowed:false,confirmation_advanced:false}};
      if(stopped()||page.data.stop_requested===true){
        page.data.stop_requested=true;
        return page;
      }
      if(live&&!live.connected){
        Object.assign(page.data,{connection_verified:false,resync_required:true});
        return page;
      }
      if(page.data.resync_required===true){
        // The original event batch is still unread. A fresh, verified echo
        // for this Hold supersedes the old connection warning only. Never
        // replace the batch with the new head or replay its write hints.
        if(!live?.connected||page.data.connection_verified!==false)return page;
        delete page.data.resync_required;
        delete page.data.connection_verified;
        Object.assign(page.data,{reconnected:true,original_wake_reason:page.data.wake_reason,
          wake_reason:"reconnected",hint:"重连后重读原页。核对原单与控制状态，再用 next_wait 续读。"});
      }
      return continueObservation(this.withWait(page,scope,"p0",delivery.sent),{watch:delivery.watch});
    };
    if(d&&!ack){
      const unread=eq(d.base,input)?replay(d):undefined;
      if(unread)return unread;
      if(!eq(d.base,input)){
        if(pending&&d.pending_confirmation===pending){
          delete d.pending_confirmation;
          try{this.save();}catch{d.pending_confirmation=pending;}
        }
        return error("revision_cursor_pair_mismatch",d.base,!!pending,pending?.confirmation_ms??null,d.base.event_cursor);
      }
    }
    // Confirming the original pair is a consumer-side checkpoint. Persist it
    // before the new read starts so a cancelled or failed wait cannot erase it.
    if(ack&&d){
      const before={...d};
      d.base={...d.sent!};delete d.sent;delete d.page;delete d.watch;
      d.pending_confirmation={pair:{...d.base},confirmation_ms:Math.floor(performance.now())};
      try{this.save();}catch(e){delete d.pending_confirmation;Object.assign(d,before);throw e;}
    }
    const confirmation=ack&&d?d.pending_confirmation:pending;
    const advanced=!!confirmation;
    const confirmationMs=confirmation?.confirmation_ms??null;
    const settle=()=>{
      if(d&&confirmation&&d.pending_confirmation===confirmation){
        delete d.pending_confirmation;
        try{this.save();}catch{d.pending_confirmation=confirmation;}
      }
    };
    const r=await read();
    const current=this.state.p0;
    if(!current||current.hold!==hold||!sameWorld(current.scope,scope))
      return error("delivery_scope_changed",undefined,advanced,confirmationMs,d?.base.event_cursor);
    if(current.delivery!==d){
      const unread=current.delivery&&replay(current.delivery);
      return unread??error("delivery_position_changed",current.delivery?.base,advanced,confirmationMs,d?.base.event_cursor);
    }
    if(r.status!=="ok"){
      Object.assign(r.data,{confirmation_advanced:advanced,
        ...(advanced?{confirmed_cursor:d?.base.event_cursor,confirmation_ms:confirmationMs}:{})});
      settle();
      if(r.status==="resync_required"&&r.data.reason==="world_or_revision_cursor_mismatch"){
        // The live ring no longer contains the requested pair. Saving the
        // old delivery forever would also reject the new DLL-provided pair.
        // Leave the caller responsible for reading the ledger before resuming.
        this.archiveP0(current);delete current.delivery;
        try{this.save();}catch(e){current.delivery=d;throw e;}
      }
      return r;
    }
    if(r.session_id!==scope.session_id||r.player_id!==scope.player_id||
      r.country_id!==scope.country_id||r.data.world_id!==scope.world_id)
      return error("delivery_scope_changed",undefined,advanced,confirmationMs,d?.base.event_cursor);
    if(stopped()){r.data.writes_allowed=false;r.data.goal_next=undefined;}
    const next={since_revision:r.revision??NaN,event_cursor:Number(r.data.continue_from_cursor??NaN)};
    if(!valid(next)||next.event_cursor<input.event_cursor||next.since_revision<input.since_revision){
      settle();
      return error("delivery_regressed",undefined,advanced,confirmationMs,d?.base.event_cursor);
    }
    r.data.confirmation_advanced=advanced;
    if(advanced){r.data.confirmed_cursor=d!.base.event_cursor;r.data.confirmation_ms=confirmationMs;}
    const base={since_revision:input.since_revision,event_cursor:input.event_cursor};
    if(!d||advanced||!eq(next,input)){
      const replacement=eq(next,input)?{base}:{base,sent:next,page:r,watch:input.watch};
      const previous=current.delivery;
      current.delivery=replacement;
      try{this.save();}catch(e){current.delivery=previous;throw e;}
    }
    return stopped()||r.data.stop_requested===true||r.data.resync_required===true?r:this.withWait(r,scope,"p0",next);
  }
  accept(method:string,r:Response){
    if(method==="get_session"||method==="observe_empire"||method==="clear_observation")this.loaded=false;
    if(method==="get_session"&&r.status==="ok"&&r.data.build_id===buildId&&multiplayer(r)){
      const p=r.data.p0 as (Partial<P0Scope>&{l0_pair?:unknown;hold_operation_id?:unknown;release_operation_id?:unknown})|undefined;
      if(r.session_id&&p?.player_id&&p.country_id!=null&&p.world_id){
        const h=this.state.p0;
        const scope={session_id:r.session_id,player_id:p.player_id,country_id:p.country_id,world_id:p.world_id};
        if(h&&sameWorld(h.scope,scope)&&typeof p.hold_operation_id==="string"&&p.hold_operation_id){
          if(h.hold===p.hold_operation_id&&h.delivery)r.data.p0_resume_pair=h.delivery.base;
          // Older checkpoints did not bind the cursor to a Hold. Keep their
          // original orders and history, never replay or confirm a foreign page.
          if(h.hold===undefined&&Object.hasOwn(h.orders,p.hold_operation_id)){
            if(h.delivery)this.archiveP0(h);
            this.state.p0={...h,hold:p.hold_operation_id,delivery:undefined};
            try{this.save();}catch(e){this.state.p0=h;throw e;}
            if(h.delivery)r.data.p0_previous_checkpoint_unverified=true;
          }
        }
        if(typeof p.hold_operation_id==="string"&&p.hold_operation_id&&!p.release_operation_id)
          r.data.next_wait=this.p0Start(scope,p.l0_pair??r.data.p0_resume_pair,p.hold_operation_id);
        r.data.p0_operation_ids=this.p0Operations(scope);
        const state=r.data.p0 as Record<string,unknown>;
        const stop=this.p0Stop(scope,state.hold_operation_id);
        if(stop)r.data.p0_stop={...stop,readback_required:true};
      }
    }
    // Every other response, including a detail read of an event, offer,
    // operation, system or economy, ends here without touching a delivery
    // pair. Only an explicit wait with the returned pair can acknowledge.
    if(r.status!=="ok"||r.data.build_id!==buildId||multiplayer(r))return;
    if(method==="clear_observation"){this.archiveP0();this.state={consumer:randomUUID(),streams:{}};this.loaded=false;this.save();return;}
    if(method!=="observe_empire"&&method!=="get_session")return;
    this.loaded=false;
    if(!r.session_id||!r.player_id||r.country_id==null||!r.data.session_generation||r.data.writes_allowed!==true)return;
    const scope={session_id:r.session_id,player_id:r.player_id,generation:String(r.data.session_generation),country_id:r.country_id};
    const matches=JSON.stringify(scope)===JSON.stringify(this.state.scope);
    if(!matches){
      if(method!=="observe_empire")return;
      const base={since_revision:r.revision,event_cursor:Number(r.data.event_cursor??NaN)};
      if(!valid(base))throw Error("Missing binding fence");
      this.archiveP0();
      this.state={consumer:this.state.consumer,scope,streams:{L0:{base},legacy:{base}}};
      this.save();
    }
    this.loaded=true;
    if(matches && method==="observe_empire" && this.state.streams.L0){
      const d=this.state.streams.L0;
      r.data.resume_pair=d.sent??d.base;
    }
    if(matches && method==="get_session"){
      this.resumed=true;
      const state=r.data.control_readback as {full_strategy?:{active?:boolean}}|undefined;
      if(state?.full_strategy?.active===true)this.state.strategy=true;
      const d=this.state.streams.L0;
      if(d){
        // The sent pair alone does not prove the model saw the previous
        // delivery. A restarted consumer may request that exact page first.
        r.data.resume_pair=d.sent??d.base;
        if(d.sent&&d.page)r.data.unacknowledged_pair=d.base;
        if(!this.state.handback)r.data.next_wait=this.waitAction(scope,"l0",d.base);
      }
      const stop=this.state.handback;
      if(stop)r.data.stop_requested={operation_id:stop.id,send_attempted:stop.sent,readback_required:true};
    }
  }
  get hasScope(){return !!this.state.scope;}
  disconnect(){this.loaded=false;}
  get ready(){return this.loaded;}
  async wait(input:WaitInput,run:()=>Promise<Page>):Promise<Page>{
    const at=performance.now(),scope=this.state.scope;
    const stream=input.level==="L0"?"L0":"legacy";
    const tokenStream=stream==="L0"?"l0":"legacy";
    const d=this.state.streams[stream];
    if(!scope||!d)return run();
    const mismatch=(why:string,resume?:Pair,advanced=false,confirmationMs:number|null=null):Page=>({status:"resync_required",session_id:input.session_id,player_id:input.player_id,
      data:{reason:why,events:[],writes_allowed:false,confirmation_advanced:advanced,
        ...(advanced?{confirmed_cursor:d.base.event_cursor,confirmation_ms:confirmationMs}:{}),resync_required:true,
        resume_from:resume,next_wait:resume?this.waitAction(scope,tokenStream,resume):undefined,
        hint:resume?"按 next_wait 重读已确认位置。":"重新读取当前战局和帝国绑定，再建立 L0 起点。",
        allow_historical_replay:false}});
    if(!this.loaded||scope.session_id!==input.session_id||scope.player_id!==input.player_id)return mismatch("consumer_scope_mismatch");
    const replay=()=>{
      if(!d.page||!d.sent)return;
      const stopped=!!this.handback(input.session_id,input.player_id);
      const page={...d.page,data:{...d.page.data,response_retry:true,confirmation_advanced:false,
        ...(stopped?{writes_allowed:false,next_wait:undefined}:{})}};
      return stopped?page:continueObservation(this.withWait(page,scope,tokenStream,d.sent),{watch:d.watch});
    };
    const ack=d.sent&&eq(d.sent,input);
    // A confirmation persisted by an earlier continuation call whose new read
    // was cancelled (or returned no page) is reported once on the next wait
    // response instead of being silently lost.
    const prior=d.pending_confirmation&&valid(d.pending_confirmation.pair)?d.pending_confirmation:undefined;
    const pending=prior&&eq(prior.pair,d.base)?prior:undefined;
    const clearPending=()=>{
      if(pending&&d.pending_confirmation===pending){
        delete d.pending_confirmation;
        try{this.save();}catch{d.pending_confirmation=pending;}
      }
    };
    if(!ack){
      const unread=replay();
      if(unread)return unread;
      if(!eq(d.base,input)){
        clearPending();
        return mismatch("revision_cursor_pair_mismatch",d.base,!!pending,pending?.confirmation_ms??null);
      }
    }
    if(ack){
      const before={...d};
      d.base=d.sent!;delete d.sent;delete d.page;delete d.watch;
      d.pending_confirmation={pair:{...d.base},confirmation_ms:Math.floor(at)};
      try{this.save();}catch(e){delete d.pending_confirmation;Object.assign(d,before);throw e;}
    }
    const confirmation=ack?d.pending_confirmation:pending;
    const advanced=!!confirmation;
    const confirmationMs=confirmation?.confirmation_ms??null;
    const settle=()=>{
      if(confirmation&&d.pending_confirmation===confirmation){
        const keep=d.pending_confirmation;
        delete d.pending_confirmation;
        try{this.save();}catch{d.pending_confirmation=keep;}
      }
    };
    // The checkpoint already records this acknowledgement before any new
    // read is attempted; a throw or process exit cannot erase that evidence.
    const r=await run();
    if(r.status!=="ok"){
      // A non-ok result is still a response after a persisted acknowledgement.
      Object.assign(r.data,{confirmation_advanced:advanced,
        ...(advanced?{confirmed_cursor:d.base.event_cursor,confirmation_ms:confirmationMs}:{})});
      if(this.state.scope===scope)settle();
      return r;
    }
    if(r.session_id!==scope.session_id||r.player_id!==scope.player_id||
       (r.country_id!=null&&r.country_id!==scope.country_id)||this.state.scope!==scope||
       (r.data.session_generation!=null&&String(r.data.session_generation)!==scope.generation)){
      return mismatch("delivery_scope_changed",undefined,advanced,confirmationMs);
    }
    // A handback invalidates business authority while the wait was in flight.
    // Keep the page and its pair, but never return or persist writes_allowed.
    const stopped=!!this.handback(scope.session_id,scope.player_id);
    if(stopped)r.data.writes_allowed=false;
    if(d.sent||!eq(d.base,input))
      return replay()??mismatch("delivery_position_changed",d.base,advanced,confirmationMs);
    const next={since_revision:r.revision??NaN,event_cursor:Number(r.data.continue_from_cursor??r.data.event_cursor??NaN)};
    if(!valid(next)||next.event_cursor<d.base.event_cursor||next.since_revision<d.base.since_revision){
      settle();
      return mismatch("delivery_regressed",undefined,advanced,confirmationMs);
    }
    Object.assign(r.data,{continue_from_cursor:next.event_cursor,confirmed_cursor:d.base.event_cursor,
      confirmation_advanced:advanced,consumer_resumed:this.resumed,qualified_request_ms:Math.floor(at),
      first_return_ms:Math.floor(performance.now()),model_delivery_ms:null,
      confirmation_ms:advanced?confirmationMs:null});
    if(!eq(next,d.base)){
      const keep=d.pending_confirmation;
      if(confirmation===keep)delete d.pending_confirmation;
      d.sent=next;d.page=r;d.watch=input.watch;
      try{this.save();}catch(e){delete d.sent;delete d.page;delete d.watch;if(keep)d.pending_confirmation=keep;throw e;}
    }else settle();
    if(stopped){delete r.data.next_wait;return r;}
    return this.withWait(r,scope,tokenStream,next);
  }
}
