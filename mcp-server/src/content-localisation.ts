import { ContentFiles, type FileSource, parallel } from "./content-files.js";

// Handle only exact formats in the mounted text. Do not invent rounding for
// fractional output or evaluate a dynamic, country-dependent game scope.
function formatNumber(value:number,format?:string){
  if(!format)return String(value);
  const f=format.replace(/^[GYR]/u,"").replace(/^%(\d)$/u,"$1%");
  const match=/^([0-2])(=\+)?(%)?$/u.exec(f);
  if(!match)return;
  const scaled=match[3]?value*100:value;
  if(!Number.isFinite(scaled))return;
  const text=scaled.toFixed(Number(match[1]));
  if(Math.abs(Number(text)-scaled)>Number.EPSILON*Math.max(1,Math.abs(scaled)))return;
  return (match[2] && scaled>0?"+":"")+text+(match[3]??"");
}

// Most text belongs to unrelated events and other mods. Keep only key -> source
// once per requested language and a few decoded files for nearby lookups.
function* lines(text:string,language:string) {
  let active=false;
  for(const line of text.split(/\r?\n/u)){
    const header=/^\s*l_(\w+):\s*(?:#.*)?$/iu.exec(line);
    if(header){active=header[1].toLowerCase()===language;continue;}
    if(!active)continue;
    const match=/^\s*([^\s:#]+):\s*\d*\s*"((?:[^"\\]|\\.)*)"\s*(?:#.*)?$/u.exec(line);
    if(match)yield match;
  }
}

export class Localisation {
  private readonly sources=new Map<string,Promise<Map<string,FileSource>>>();
  private readonly recent=new Map<string,Promise<Map<string,string>>>();
  constructor(private readonly files:ContentFiles,
              private readonly globalNumber:(key:string)=>Promise<number|undefined>){}

  private async index(language:string) {
    const files=(await this.files.list("localisation")).filter(({name})=>{
      const suffix=/_l_([a-z_]+)\.yml$/iu.exec(name);
      return /\.yml$/iu.test(name)&&(!suffix || suffix[1].toLowerCase()===language);
    });
    const sources=new Map<string,FileSource>();
    for(let i=0;i<files.length;i+=8){
      const batch=files.slice(i,i+8);
      const texts=await parallel(batch,file=>this.read(file));
      for(const [index,text] of texts.entries())for(const [,key] of lines(text,language))
        // Detach each key from its multi-megabyte source string.
        sources.set(Buffer.from(key).toString(),batch[index]);
    }
    return sources;
  }

  private async read(file:FileSource) {
    try{return await file.read();}
    catch{this.files.warnings.add("localisation_incomplete");return "";}
  }

  private async lookup(key:string,language:string){
    let pending=this.sources.get(language);
    if(!pending){pending=this.index(language);this.sources.set(language,pending);}
    const file=(await pending).get(key);
    if(!file)return;
    const id=language+"\0"+file.name;
    let values=this.recent.get(id);
    if(!values){
      values=this.read(file).then(text=>{
        const entries=new Map<string,string>();
        for(const [,k,v] of lines(text,language))entries.set(k,v);
        return entries;
      });
      if(this.recent.size>=12)this.recent.delete(this.recent.keys().next().value!);
      this.recent.set(id,values);
    }
    const value=(await values).get(key);
    return value?{value,from:file.from}:undefined;
  }

  async text(key:string,language=this.files.language,parameters?:Map<string,number>,sources?:Set<string>) {
    let budget=40;
    const active=new Set<string>();
    const expand=async(name:string,depth:number):Promise<string|undefined>=>{
      if(depth>6 || --budget<0 || active.has(name))return;
      const source=await this.lookup(name,language);
      if(!source)return;
      const raw=source.value;
      sources?.add(source.from);
      active.add(name);
      let result="",start=0;
      for(const m of raw.matchAll(/\$([^$|\s]+)(?:\|([^$]*))?\$/gu)){
        if(budget<1 || result.length>4096)break;
        const global=/^@\w+$/u.test(m[1]);
        const param=parameters?.get(m[1])??(global?await this.globalNumber(m[1]):undefined);
        // Description parameters belong to the modifier that supplied the
        // tooltip. Unknown formats and live script scopes stay verbatim.
        const replacement=param!==undefined?formatNumber(param,m[2])
          :global?undefined:await expand(m[1],depth+1);
        result+=raw.slice(start,m.index)+(replacement??m[0]);
        start=m.index+m[0].length;
      }
      active.delete(name);
      return (result+raw.slice(start)).replace(/§./gu,"").replace(/\\n/gu,"\n").replace(/\\"/gu,'"').trim();
    };
    return expand(key,0);
  }
}
