// Read the declarative subset of Clausewitz text. Preserve duplicate keys,
// quoted strings, lists and block boundaries. Never evaluate script expressions.
export type Entry = { key:string; op:string; value:string | Entry[] };
const operator=/^(?:[!<>?]?=|==|<|>)$/u;

function* tokens(text:string):Generator<string> {
  const term=/(?:\s+|#[^\n\r]*|"(?:\\[\s\S]|[^"\\])*"|@\[[^\]]*\]|[!<>?]=|==|[{}=<>]|[^\s{}=<>"#]+|.)/gu;
  for(const m of text.matchAll(term)) {
    const value=m[0];
    if(!/^[\s#]/u.test(value))yield value;
  }
}
function unquote(s:string) {
  if(s==='"')throw new Error("Unterminated quote");
  return s.startsWith('"')?s.slice(1,-1).replace(/\\(["\\])/gu,"$1"):s;
}

export function parseScript(text:string):Entry[] {
  const source=tokens(text);
  const next=():string|undefined=>source.next().value;
  let token=next();
  function block(depth:number):Entry[] {
    if(depth>96)throw new Error("Excessive script nesting");
    const entries:Entry[]=[];
    while(token!==undefined && token!=="}"){
      const first=token;
      let key="",op="";
      if(first!=="{"){
        token=next();
        if(token===undefined||!operator.test(token)){
          entries.push({key,op,value:unquote(first)});
          continue;
        }
        key=unquote(first);
        op=token;
        token=next();
      }
      if(token===undefined||token==="}")throw new Error("Missing value");
      if(token==="{"){
        token=next();
        entries.push({key,op,value:block(depth+1)});
      }else entries.push({key,op,value:unquote(token)});
      token=next();
    }
    if((depth===0)!==(token===undefined))throw new Error("Unbalanced script block");
    return entries;
  }
  return block(0);
}

export function scalar(entries:Entry[],key:string):string|undefined {
  const found=entries.find(e=>e.key===key && e.op==="=");
  return typeof found?.value==="string"?found.value:undefined;
}

export function strings(entries:Entry[],key:string) {
  const values:string[]=[];
  for(const entry of entries)if(entry.key===key && entry.op==="="){
    if(typeof entry.value==="string")values.push(entry.value);
    else for(const sub of entry.value)if(!sub.key && typeof sub.value==="string")values.push(sub.value);
  }
  return values;
}

// Literal arithmetic used by e.g. inline job grants and MOD hull prices.
// Clausewitz drops the leading @ on variable names inside @[ ... ].
// Only reduce the observed single-operation forms, never execute script.
const literal=/^[+-]?(?:\d+(?:\.\d*)?|\.\d+)$/u;
const operation=/^@\[\s*([+-]?(?:@?[a-zA-Z_]\w*|\d+(?:\.\d*)?|\.\d+))\s*([+*])\s*([+-]?(?:@?[a-zA-Z_]\w*|\d+(?:\.\d*)?|\.\d+))\s*\]$/u;
export async function scriptNumber(raw:string,lookup:(key:string)=>Promise<string|undefined>):Promise<number|undefined>{
  const active=new Set<string>();
  async function resolve(value:string,inside=false):Promise<number|undefined>{
    if(literal.test(value))return Number.isFinite(+value)?+value:undefined;
    if(value.startsWith("@[")){
      const expr=operation.exec(value);
      if(!expr)return;
      const left=await resolve(expr[1],true),right=await resolve(expr[3],true);
      if(left===undefined||right===undefined)return;
      const result=expr[2]==="+"?left+right:left*right;
      return Number.isFinite(result)?result:undefined;
    }
    if(!inside && !value.startsWith("@"))return;
    const key="@"+value.replace(/^[+-]?@?/u,"");
    if(active.size>=10 || active.has(key))return;
    active.add(key);
    const variable=await lookup(key);
    const result=variable===undefined?undefined:await resolve(variable);
    active.delete(key);
    return result===undefined?undefined:value.startsWith("-")?-result:result;
  }
  return resolve(raw);
}
