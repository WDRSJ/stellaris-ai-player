import { execFile } from "node:child_process";
import { open, readFile, readdir, stat, type FileHandle } from "node:fs/promises";
import { basename, dirname, join, resolve } from "node:path";
import { promisify } from "node:util";
import { inflateRaw } from "node:zlib";
import { parseScript, scalar, strings } from "./content-script.js";

export type Roots = {game:string; user:string};
export type FileSource = {from:string; name:string; read:()=>Promise<string>};
type Layer = {from:string; replace:string[]; directory?:string; archive?:FileSource[]};

// PlayerContext::ProcessIdentity includes the Windows process creation FILETIME.
// A reused PID must not select a different installation or another user's data.
export async function processRoots(session:string):Promise<Roots> {
  const match=/^(?:sp-)?([1-9]\d{0,9})-(\d{1,20})-\d+$/u.exec(session);
  if(!match || process.platform!=="win32")throw new Error("unknown_session");
  const command=[
    "$ErrorActionPreference='Stop'",
    "[Console]::OutputEncoding=[Text.UTF8Encoding]::new($false)",
    "$p=Get-Process -Id "+match[1],
    "if($p.ProcessName -ne 'stellaris' -or $p.StartTime.ToUniversalTime().ToFileTimeUtc().ToString() -ne '"+match[2]+"'){exit 2}",
    "@{exe=$p.Path;docs=[Environment]::GetFolderPath('MyDocuments')} | ConvertTo-Json -Compress"
  ].join(";");
  const { stdout }=await promisify(execFile)("powershell.exe",["-NoProfile","-NonInteractive","-Command",command],
    {encoding:"utf8",windowsHide:true,timeout:5000,maxBuffer:8192});
  const paths=JSON.parse(stdout.trim());
  if(!paths.docs || !paths.exe || basename(paths.exe).toLowerCase()!=="stellaris.exe")throw new Error("unknown_installation");
  const game=dirname(paths.exe);
  const redirect=(await optional(join(game,"userdir.txt")))?.trim();
  return {game,user:redirect?resolve(game,redirect):join(paths.docs,"Paradox Interactive","Stellaris")};
}

function slash(path:string){return path.replaceAll("\\","/").replace(/^\.\//u,"").replace(/\/+$/u,"");}
function relative(path:string){return !!path && !/^(?:\/|[a-z]:)/iu.test(path) && !path.split("/").includes("..");}
function absent(e:unknown){return (e as NodeJS.ErrnoException).code==="ENOENT";}
async function optional(path:string) {
  try{return (await readFile(path,"utf8")).replace(/^\uFEFF/u,"");}
  catch(e){if(!absent(e))throw e;}
}
export async function parallel<T,R>(items:T[],transform:(item:T)=>Promise<R>) {
  const out:R[]=[];
  let i=0;
  await Promise.all(Array.from({length:Math.min(items.length,8)},async()=>{
    while(i<items.length){const index=i++;out[index]=await transform(items[index]);}
  }));
  return out;
}

// DLC and archived mods use ZIP. Read just the central directory and the
// requested member. Text never needs a temporary directory or an extraction.
const maxText=64*1024*1024;
const inflate=promisify(inflateRaw);
async function bytes(file:FileHandle,pos:number,size:number) {
  if(pos<0 || size>maxText)throw new Error("unsupported_archive");
  const data=Buffer.allocUnsafe(size);
  for(let read=0;read<size;){
    const {bytesRead}=await file.read(data,read,size-read,pos+read);
    if(!bytesRead)throw new Error("incomplete_archive");
    read+=bytesRead;
  }
  return data;
}
async function member(path:string,position:number,packed:number,size:number,method:number){
  const file=await open(path,"r");
  try{
    const header=await bytes(file,position,30);
    if(header.readUInt32LE(0)!==0x04034b50 || size>maxText || (method!==8 && method!==0))
      throw new Error("unsupported_member");
    const data=await bytes(file,position+30+header.readUInt16LE(26)+header.readUInt16LE(28),packed);
    const raw=method===0?data:await inflate(data,{maxOutputLength:maxText});
    if(raw.length!==size)throw new Error("incomplete_member");
    return raw.toString("utf8");
  }finally{await file.close();}
}
async function archive(path:string,from:string) {
  const file=await open(path,"r");
  try{
    const length=(await file.stat()).size;
    const n=Math.min(65535+22,length);
    const tail=await bytes(file,length-n,n);
    let end=n-22;
    while(end>=0 && (tail.readUInt32LE(end)!==0x06054b50 || end+22+tail.readUInt16LE(end+20)!==n))end--;
    if(end<0)throw new Error("bad_archive");
    const dir=await bytes(file,tail.readUInt32LE(end+16),tail.readUInt32LE(end+12));
    const entries:FileSource[]=[];
    for(let pos=0;pos<dir.length;){
      if(dir.readUInt32LE(pos)!==0x02014b50)throw new Error("bad_directory");
      const count=dir.readUInt16LE(pos+28);
      const name=slash(dir.toString("utf8",pos+46,pos+46+count));
      if(/^(?:common\/.+\.txt|localisation\/.+\.yml)$/iu.test(name) && relative(name)){
        const method=dir.readUInt16LE(pos+10),packed=dir.readUInt32LE(pos+20);
        const size=dir.readUInt32LE(pos+24),offset=dir.readUInt32LE(pos+42);
        entries.push({name,from,read:()=>member(path,offset,packed,size,method)});
      }
      pos+=46+count+dir.readUInt16LE(pos+30)+dir.readUInt16LE(pos+32);
    }
    return entries;
  }finally{await file.close();}
}

async function directoryFiles(root:string,folder:string,from:string,deep:boolean):Promise<FileSource[]> {
  const files:FileSource[]=[];
  async function scan(dir:string,depth:number){
    if(depth>16)return;
    let children;
    try{children=await readdir(join(root,dir),{withFileTypes:true});}
    catch(e){if(absent(e))return;throw e;}
    for(const child of children){
      const name=dir+"/"+child.name;
      if(child.isDirectory() && deep)await scan(name,depth+1);
      if(child.isFile() && (dir==="dlc" || /\.(?:txt|yml|dlc)$/iu.test(name))) {
        files.push({name,from,read:()=>readFile(join(root,name),"utf8")});
      }
    }
  }
  await scan(folder,0);
  return files;
}

async function makeLayer(base:string,descriptor:string,kind:"mod"|"dlc",position:number):Promise<Layer>{
  const entries=parseScript(await readFile(join(base,descriptor),"utf8"));
  const name=scalar(entries,"name")?.replace(/[\u0000-\u001f]/gu," ").trim();
  const from=kind+":"+(name && !/[\\/]/u.test(name)?name.slice(0,90):String(position+1));
  const zip=scalar(entries,"archive");
  const path=zip??scalar(entries,"path");
  if(!path)throw new Error("missing_content");
  const location=resolve(base,slash(path));
  const replace=strings(entries,"replace_path").map(p=>slash(p).toLowerCase()).filter(relative);
  if(zip)return {from,replace,archive:await archive(location,from)};
  if(!(await stat(location)).isDirectory())throw new Error("missing_content");
  return {from,replace,directory:location};
}

export class ContentFiles {
  private readonly lists=new Map<string,Promise<FileSource[]>>();
  private constructor(private readonly layers:Layer[],readonly language:string,readonly warnings:Set<string>){}

  static async discover({game,user}:Roots) {
    const warnings=new Set<string>();
    const [load,pdx,settings,dlc]=await Promise.all([
      optional(join(user,"dlc_load.json")),optional(join(user,"pdx_settings.txt")),optional(join(user,"settings.txt")),
      directoryFiles(game,"dlc","game",true)
    ]);
    const manifest=load?JSON.parse(load):{};
    if(!Array.isArray(manifest.enabled_mods) || !Array.isArray(manifest.disabled_dlcs))warnings.add("playset_unconfirmed");
    const lang=/"?language"?\s*=\s*\{\s*value\s*=\s*"?l_(\w+)/iu.exec(pdx??"")?.[1]
      ??/^\s*language\s*=\s*"?l_(\w+)/imu.exec(settings??"")?.[1];
    if(!lang)warnings.add("language_unconfirmed");
    const disabled=new Set<string>((manifest.disabled_dlcs??[]).map((p:string)=>slash(p).toLowerCase()));
    const paths=dlc.map(d=>d.name).filter(name=>/\.dlc$/iu.test(name)&&!disabled.has(name.toLowerCase())).sort();
    const descriptors=[...paths.map(path=>({base:game,path,kind:"dlc" as const})),
      ...(manifest.enabled_mods??[]).map((p:string)=>({base:user,path:slash(p),kind:"mod" as const}))];
    const loaded=await parallel(descriptors.map((item,index)=>({item,index})),async({item,index})=>{
      const {base,path,kind}=item;
      try{
        if(!relative(path) || kind==="mod"&&!/^mod\/.+\.mod$/iu.test(path))throw new Error("invalid_descriptor");
        return await makeLayer(base,path,kind,index);
      }catch{warnings.add(kind+"_source_incomplete");}
    });
    const layers:Layer[]=[{from:"game",directory:game,replace:[]}];
    for(const layer of loaded)if(layer)layers.push(layer);
    return new ContentFiles(layers,lang?.toLowerCase()??"english",warnings);
  }

  list(folder:string) {
    const cached=this.lists.get(folder);
    if(cached)return cached;
    const result=this.files(folder);
    this.lists.set(folder,result);
    return result;
  }

  private async files(folder:string) {
    const deep=folder==="localisation"||folder==="common/inline_scripts";
    const sources=await parallel(this.layers,async layer=>{
      if(layer.archive)return layer.archive.filter(file=>{
        const name=file.name.toLowerCase();
        return name.startsWith(folder+"/")&&(deep||!name.slice(folder.length+1).includes("/"));
      });
      try{return await directoryFiles(layer.directory!,folder,layer.from,deep);}
      catch{this.warnings.add("content_directory_incomplete");return [];}
    });
    // Launcher / CWTools conflict model: successive mounts replace paths and
    // files; database precedence is then determined by the resulting filenames.
    const byPath=new Map<string,FileSource>();
    for(const [index,files] of sources.entries()){
      for(const prefix of this.layers[index].replace){
        for(const key of byPath.keys())if(key===prefix || key.startsWith(prefix+"/"))byPath.delete(key);
      }
      for(const file of files)byPath.set(file.name.toLowerCase(),file);
    }
    const priority=(file:FileSource)=>Number(/^localisation\/replace\//iu.test(file.name));
    return [...byPath.values()].sort((a,b)=>priority(a)-priority(b) || Buffer.compare(Buffer.from(a.name),Buffer.from(b.name)));
  }
}
