import type { CallToolResult } from "@modelcontextprotocol/sdk/types.js";
import { z } from "zod";
import { READ_BUDGET, decisionTables } from "./response-page.js";

export const responseView=z.enum(["decision","records","full"]).optional();

// A layout for people and text clients. Break only after complete JSON
// tokens. A quoted string, identifier, number or escape is never split.
export function readableJSON(text:string,width=320){
  if(text.length<=width)return text;
  const lines:string[]=[];
  let quote=false,start=0,comma=0;
  for(let i=0;i<text.length;i++){
    const c=text[i];
    if(quote&&c==="\\"){i++;continue;}
    if(c==='"'){quote=!quote;continue;}
    if(!quote&&c===','){
      if(i+1-start>width&&comma>start){
        lines.push(text.slice(start,comma));start=comma;
      }
      comma=i+1;
    }
  }
  if(text.length-start>width&&comma>start){
    lines.push(text.slice(start,comma));start=comma;
  }
  lines.push(text.slice(start));
  return lines.join("\n");
}

type Path=(string|number)[];
// Explicit JSON Lines representation for text consumers. [path,value]
// merges object fields at path, or supplies a single value. The third
// element is the starting index of a slice of a long array. Numeric path
// components are array positions; a numeric string is still an object key.
// A complete structuredContent object is always present for MCP clients.
export function decisionRecords(value:unknown,width=384,root:Path=[]){
  const lines:string[]=[];
  const put=(path:Path,v:unknown,start?:number)=>{
    lines.push(JSON.stringify(start==null?[path,v]:[path,v,start]));
  };
  const visit=(path:Path,v:unknown,length?:number)=>{
    const pathSize=JSON.stringify(path).length;
    if(!v||typeof v!=="object"||!Object.keys(v).length||(length??JSON.stringify(v).length)+pathSize<width){
      put(path,v);return;
    }
    const array=Array.isArray(v);
    const budget=Math.max(64,width-pathSize-(array?16:6));
    let used=0;
    const chunk:[number|string,unknown][]=[];
    const flush=()=>{
      if(!chunk.length)return;
      if(array)put(path,chunk.map(kv=>kv[1]),Number(chunk[0][0]));
      else put(path,Object.fromEntries(chunk));
      used=0;chunk.length=0;
    };
    for(const [field,child] of Object.entries(v)){
      const key=array?Number(field):field;
      const raw=JSON.stringify(child);
      if(raw===undefined&&!array)continue;
      const length=raw?.length??4;
      const len=length+(array?1:JSON.stringify(field).length+2);
      if(used+len>budget)flush();
      if(len>budget&&child&&typeof child==="object")visit([...path,key],child,length);
      else {chunk.push([key,child]);used+=len;}
    }
    flush();
  };
  visit(root,value);
  return lines.join("\n");
}
// At the public MCP boundary a view must never change an order's schema,
// fingerprint, game parameters or dispatch path. Compact only the capability
// maps in these receipts. Keep every native value and executable argument.
export function receiptLayout(answer:CallToolResult,view:unknown):CallToolResult{
  if(view!=="decision"&&view!=="records")return answer;
  const v=answer.structuredContent;
  const data=v?.data;
  if(v&&data&&typeof data==="object"&&!Array.isArray(data)&&answer.content[0]?.type==="text"){
    const {action_capabilities,p0}=data as Record<string,unknown>;
    if(action_capabilities||p0){
      const fields=decisionTables({...(action_capabilities?{action_capabilities}:{}),...(p0?{p0}:{})});
      const body={...v,data:{...data,...fields}};
      const text=JSON.stringify(body);
      if(Buffer.byteLength(text)<=Buffer.byteLength(answer.content[0].text))
        answer={...answer,structuredContent:body,content:[{...answer.content[0],text},...answer.content.slice(1)]};
    }
  }
  return layout(answer,view);
}

export function layout(answer:CallToolResult,view:unknown):CallToolResult{
  if(view!=="decision"&&view!=="records")return answer;
  const first=answer.content[0];
  if(first?.type!=="text"||!answer.structuredContent)return answer;
  // Never parse a human diagnostic, rewrite an existing cached reply or
  // split an executable argument. Budget JSON Lines independently from JSON.
  // A single oversized page can still use the regular JSON representation.
  let raw:unknown;
  try{raw=JSON.parse(first.text);}catch{return answer;}
  let text=view==="records"?decisionRecords(raw):readableJSON(first.text);
  if(view==="records"&&Buffer.byteLength(text)>READ_BUDGET)text=readableJSON(first.text);
  if(text!==first.text&&Buffer.byteLength(text)<=READ_BUDGET)
    return {...answer,content:[{...first,text},...answer.content.slice(1)]};
  return answer;
}
