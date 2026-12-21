import { StdioServerTransport } from "@modelcontextprotocol/sdk/server/stdio.js";
import type { JSONRPCMessage } from "@modelcontextprotocol/sdk/types.js";
import { READ_BUDGET } from "./response-page.js";

type Row=Record<string,unknown>;
const record=(x:unknown):x is Row=>typeof x==="object" && x!==null && !Array.isArray(x);
type Pending={name:string; start:number; session?:string; diagnostic:boolean; read:boolean};
class Counts {
  calls=0; replies=0; bytes=0; queries=0; queryBytes=0;
  waits=0; timeouts=0; eventReturns=0;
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
    if(p.read){this.queries++;this.queryBytes+=bytes}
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
    if(p.diagnostic && body.status==="ok" && record(d.dll_orders) && d.dll_orders.session_id===id){
      const orders=d.dll_orders;
      const diagnostics={event_delivery:d.l0_delivery??null,process:this.total.snapshot(orders.process),
        session:session?{session_id:id,...session.snapshot(orders.session)}:null,
        unit:"UTF-8 MCP content text",snapshot:"includes this call, excludes its response",
        order_scope:"DLL tracked asynchronous orders",mp_supported:false};
      const updated={...body,data:{...d,diagnostics,dll_orders:undefined,l0_delivery:undefined}};
      const text=JSON.stringify(updated);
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
