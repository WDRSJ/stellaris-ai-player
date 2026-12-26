import { appendFileSync, mkdirSync, readFileSync, renameSync, statSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { isDeepStrictEqual } from "node:util";
import { label, record, type Row } from "./player-dispatch.js";

export type Identity={session:string;player:string;country:number;generation:string;world?:string};
export type EntryRecord={actor:Identity;batch_id:string;operation_id:string;method:string;intent:Row;after?:string[];
  note?:string;when:number;control?:unknown;client_rejection?:string;rejection_status?:string};
const limit=4*1024*1024;

// The bridge remains the authority for execution and delivery. This journal
// records dispatch intent *before* an IPC send, including the ambiguous window
// between a lost reply and a server restart. Its existence is never an ACK.
export class OrderBook{
  private size=0;
  private rows:EntryRecord[]=[];
  private readonly path?:string;
  constructor(private readonly dir?:string){
    if(dir)this.path=join(dir,"batches.jsonl");
  }
  private load(){
    if(!this.path)return;
    let size:number;
    try{size=statSync(this.path).size;}catch(error){
      if((error as NodeJS.ErrnoException).code==="ENOENT"&&!this.size)return;
      throw error;
    }
    if(this.size===size)return;
    const rows:EntryRecord[]=[];
    for(const s of readFileSync(this.path,"utf8").split("\n")){
      if(!s)continue;
      const r=JSON.parse(s);
      if(r.type==="not_submitted"){
        const prior=rows.find(e=>e.operation_id===r.operation_id&&e.batch_id===r.batch_id&&isDeepStrictEqual(e.actor,r.actor));
        if(!prior||typeof r.reason!=="string")throw Error("order_book_unreadable");
        prior.client_rejection=r.reason;
        if(typeof r.status==="string")prior.rejection_status=r.status;
        continue;
      }
      if(!record(r.actor)||!record(r.intent)||typeof r.method!=="string"||
         !label.safeParse(r.batch_id).success||!label.safeParse(r.operation_id).success)
        throw Error("order_book_unreadable");
      rows.push(r);
    }
    this.rows=rows;
    this.size=size;
  }
  list(actor:Identity,batch?:string){
    this.load();
    return this.rows.filter(row=>(!batch||row.batch_id===batch)&&isDeepStrictEqual(row.actor,actor));
  }
  find(actor:Identity,id:string){
    return this.list(actor).find(row=>row.operation_id===id);
  }
  // Only for an explicit pre-dispatch refusal. Transport errors and an empty
  // ledger are *not* proof that an order never reached the game.
  rejected(actor:Identity,id:string,reason:string,status="invalid_request"){
    const row=this.find(actor,id);
    if(!row||row.client_rejection)return;
    if(this.path){
      const line=JSON.stringify({type:"not_submitted",actor,operation_id:id,batch_id:row.batch_id,reason,status})+"\n";
      appendFileSync(this.path,line,{mode:0o600,flush:true});
      this.size+=Buffer.byteLength(line);
    }
    row.client_rejection=reason;
    row.rejection_status=status;
  }
  reserve(row:EntryRecord){
    const prior=this.find(row.actor,row.operation_id);
    if(prior)return prior;
    const line=JSON.stringify(row)+"\n";
    if(this.path&&this.dir){
      mkdirSync(this.dir,{recursive:true});
      if(this.size+Buffer.byteLength(line)>limit||this.rows.length>=2048){
        let total=0,start=this.rows.length;
        while(start>0&&this.rows.length-start<1536){
          const n=Buffer.byteLength(JSON.stringify(this.rows[start-1]))+1;
          if(total+n>limit*0.75)break;
          total+=n;start--;
        }
        const kept=this.rows.slice(start);
        const tmp=this.path+"."+process.pid+".tmp";
        writeFileSync(tmp,kept.map(v=>JSON.stringify(v)+"\n").join(""),{mode:0o600,flush:true});
        renameSync(tmp,this.path);
        this.rows=kept;
        this.size=total;
      }
      appendFileSync(this.path,line,{mode:0o600,flush:true});
      this.size+=Buffer.byteLength(line);
    }
    this.rows.push(row);
    if(!this.path&&this.rows.length>2048)this.rows.shift();
  }
}
