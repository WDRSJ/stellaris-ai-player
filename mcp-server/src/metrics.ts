import { StdioServerTransport } from "@modelcontextprotocol/sdk/server/stdio.js";
import type { JSONRPCMessage } from "@modelcontextprotocol/sdk/types.js";
import { decisionRecords, readableJSON } from "./decision-text.js";
import { READ_BUDGET } from "./response-page.js";

type Row=Record<string,unknown>;
const record=(x:unknown):x is Row=>typeof x==="object" && x!==null && !Array.isArray(x);
type Pending={name:string; start:number; session?:string; diagnostic:boolean; read:boolean; view?:string};
class Counts {
  calls=0; replies=0; bytes=0; queries=0; queryBytes=0;
  waits=0; timeouts=0; eventReturns=0;
  private batchItems=0; private reused=0; private unchanged=0; private edits=0;
  private orderItems=0; private uncertain=0; private invalid=0; private withMaterials=0;
  private views=new Map<string,number>();
  // Fixed memory rolling samples. Exclude intentional waits from read latency.
  private samples:{bytes:number;ms:number}[]=[];
  private slot=0;
  private quantiles(field:"bytes"|"ms"){
    const values=this.samples.map(s=>s[field]).sort((a,b)=>a-b);
    const at=(p:number)=>values[Math.ceil(values.length*p)-1]??null;
    return {n:values.length,p50:at(.5),p95:at(.95)};
  }
  tools=new Map<string,number>();
  first:string|null=null; last:string|null=null;
  constructor(readonly start:number){}
  count(p:Pending){
    this.calls++;
    const key=this.tools.has(p.name)||this.tools.size<128?p.name:"other";
    this.tools.set(key,(this.tools.get(key)??0)+1);
    if(p.name==="ai_player_wait_for_update") this.waits++;
  }
  response(p:Pending,bytes:number,body:Row,data:Row){
    this.replies++;this.bytes+=bytes;
    if(p.read){
      this.queries++;this.queryBytes+=bytes;
      if(p.name!=="ai_player_wait_for_update"){
        this.samples[this.slot]={bytes,ms:Math.round(performance.now()-p.start)};
        this.slot=(this.slot+1)%512;
      }
      const mode=p.view??"legacy";
      this.views.set(mode,(this.views.get(mode)??0)+1);
    }
    if(body.status==="invalid_request")this.invalid++;
    if(body.status==="outcome_unknown")this.uncertain++;
    if(p.name==="ai_player_execute_batch"&&Array.isArray(body.results)){
      for(const r of body.results)if(record(r)){
        this.batchItems++;
        if(r.same_as_index!==undefined)this.reused++;
        if(r.unchanged===true)this.unchanged++;
        if(Array.isArray(r.changes))this.edits++;
        if(r.status==="invalid_request")this.invalid++;
      }
    }
    if(p.name==="ai_player_submit_orders"&&Array.isArray(data.results)){
      this.orderItems+=data.results.length;
      this.uncertain+=data.results.filter(r=>record(r)&&r.status==="outcome_unknown").length;
    }
    if(Array.isArray(data.decision_reads)&&data.decision_reads.length)this.withMaterials++;
    if(p.name==="ai_player_wait_for_update" && body.status==="ok"){
      if(data.wake_reason==="timeout") this.timeouts++;
      if(Array.isArray(data.events) && data.events.length>0) this.eventReturns++;
    }
    if(typeof body.game_date==="string"){
      this.first??=body.game_date;
      this.last=body.game_date;
    }
  }
  snapshot(orders:unknown){
    return {wall_clock_elapsed_ms:Math.floor(performance.now()-this.start),
      calls:this.calls,top_tools:Object.fromEntries([...this.tools].sort((a,b)=>b[1]-a[1]).slice(0,10)),
      responses:this.replies,byte_count:this.bytes,average_bytes:this.replies?Math.round(this.bytes/this.replies):null,
      query_responses:this.queries,query_byte_count:this.queryBytes,average_query_bytes:this.queries?Math.round(this.queryBytes/this.queries):null,
      waits:this.waits,timeouts:this.timeouts,event_returns:this.eventReturns,game_date_start:this.first,game_date_end:this.last,
      recent_non_wait_reads:{bytes:this.quantiles("bytes"),elapsed_ms:this.quantiles("ms")},
      read_views:Object.fromEntries(this.views),batch_read_results:this.batchItems,shared_reads:this.reused,
      unchanged:this.unchanged,changed_patches:this.edits,batch_order_results:this.orderItems,
      invalid_requests:this.invalid,unknown_outcomes:this.uncertain,waits_with_readback:this.withMaterials,
      dll_orders:orders??null,model_tokens:null,goal_rounds:null};
  }
}

// Count requests at the JSON-RPC boundary, including validation failures. No payload logs.
// Byte counts use the delivered UTF-8 text once, excluding the duplicate structuredContent.
export class MeteredStdio extends StdioServerTransport {
  routes=new Map<string,{name:string;op?:string}>();
  private readonly total=new Counts(0);
  private readonly sessions=new Map<string,Counts>();
  private readonly pending=new Map<string|number,Pending>();
  private readonly reads=new Set<string>();
  readOnly(name:string){this.reads.add(name)}
  override async start(){
    const receive=this.onmessage;
    this.onmessage=(message)=>{
      if("method" in message && message.method==="tools/call" && "id" in message){
        const args=message.params?.arguments;
        const name=message.params?.name;
        if(typeof name==="string"){
          // Translate only exact legacy names. Do not allow a cached call to
          // select another action or supply an operation discriminator.
          const target=this.routes.get(name);
          if(target && message.params && (args===undefined || record(args)) && !(record(args) && "op" in args)){
            message.params.name=target.name;
            if(target.op)message.params.arguments={...args,op:target.op};
          }
          const p={name:name.length<=100?name:"unknown",start:performance.now(),
            read:this.reads.has(target?.name??name),diagnostic:record(args)&&args.diagnostics===true,
            view:record(args)&&typeof args.view==="string"&&["records","decision","full"].includes(args.view)?args.view:
              record(args)&&record(args.next_wait)&&args.next_wait.view==="records"?"records":
              record(args)&&args.brief===true?"brief":undefined,
            session:record(args)&&typeof args.session_id==="string"?args.session_id:undefined};
          this.pending.set(message.id,p);this.total.count(p);
        }
      }
      receive?.(message);
    };
    await super.start();
  }
  override async send(message:JSONRPCMessage){
    if(!("id" in message) || message.id==null || "method" in message)return super.send(message);
    const p=this.pending.get(message.id);
    if(!p)return super.send(message);
    this.pending.delete(message.id);
    const result="result" in message && record(message.result)?message.result:{};
    const body=record(result.structuredContent)?result.structuredContent:{};
    const d=record(body.data)?body.data:{};
    const id=typeof body.session_id==="string"?body.session_id:p.session;
    let session=id?this.sessions.get(id):undefined;
    if(!session && id && body.session_id===id && body.status==="ok" && d.is_multiplayer!==true){
      if(this.sessions.size>=16)this.sessions.delete(this.sessions.keys().next().value!);
      session=new Counts(p.start);this.sessions.set(id,session);
    }
    session?.count(p);
    const content=Array.isArray(result.content)?result.content:[];
    if(!p.view&&typeof content[0]?.text==="string"&&content[0].text.startsWith("[["))p.view="records";
    if(p.diagnostic && body.status==="ok" && record(d.dll_orders) && d.dll_orders.session_id===id){
      const orders=d.dll_orders;
      const diagnostics={event_delivery:d.l0_delivery??null,process:this.total.snapshot(orders.process),
        session:session?{session_id:id,...session.snapshot(orders.session)}:null,
        unit:"UTF-8 MCP content text",snapshot:"includes this call, excludes its response",
        order_scope:"DLL tracked asynchronous orders",mp_supported:false};
      const updated={...body,data:{...d,diagnostics,dll_orders:undefined,l0_delivery:undefined}};
      const raw=JSON.stringify(updated);
      const text=p.view==="records"?decisionRecords(JSON.parse(raw)):p.view==="decision"?readableJSON(raw):raw;
      if(Buffer.byteLength(text)<=READ_BUDGET && content[0]?.type==="text"){
        result.structuredContent=updated;content[0].text=text;
      }
    }
    const bytes=content.length?content.reduce((n:number,c:Row)=>n+(typeof c.text==="string"?Buffer.byteLength(c.text):0),0):
      Buffer.byteLength(JSON.stringify("error" in message?message.error:result));
    await super.send(message);
    this.total.response(p,bytes,body,d);session?.response(p,bytes,body,d);
  }
}
