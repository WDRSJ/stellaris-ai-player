/** External JSON-RPC client for an unpacked Windows distribution.
 * Only protocol.pipe_name changes, in a disposable copy. No test mode
 * or test transport is compiled into the server. */
import assert from "node:assert/strict";
import {spawn,execFileSync} from "node:child_process";
import {randomUUID} from "node:crypto";
import {cpSync,mkdirSync,mkdtempSync,readFileSync,writeFileSync,existsSync,rmSync,statSync,readdirSync} from "node:fs";
import {join,resolve} from "node:path";
import {createInterface} from "node:readline";
import {createServer} from "node:net";
import {once} from "node:events";
import {cpus} from "node:os";

const json=path=>JSON.parse(readFileSync(path,"utf8").replace(/^\uFEFF/,""));
export const profile=()=>({platform:process.platform,arch:process.arch,cpu:cpus()[0].model,logical_processors:cpus().length});
export const summary=values=>{
  const sorted=[...values].sort((a,b)=>a-b);
  const at=q=>Number(sorted[Math.ceil(q*sorted.length)-1].toFixed(3));
  return {n:values.length,p50:at(.50),p95:at(.95),max:at(1),total:Number(values.reduce((a,b)=>a+b,0).toFixed(3))};
};
export async function isolated(plugin,folder,fn) {
  const base=mkdtempSync(join(resolve(folder),"安装 MCP "));
  const root=join(base,"plugins","stellaris-ai-player");
  const clients=new Set(),sockets=new Set();
  const failed=[];
  const frames=[];
  const pipe="sap_test_"+randomUUID().replaceAll("-","");
  let native;
  const server=createServer(socket=>{
    // readline re-emits the input socket's error on its own EventEmitter.
    // A client can disconnect between receiving a frame and writing its reply.
    // The RPC caller still checks the expected reply or lost-response outcome.
    const onPipeError=error=>{
      if(!["EPIPE","ECONNRESET"].includes(error.code)&&!failed.includes(error))failed.push(error);
    };
    socket.on("error",onPipeError);
    sockets.add(socket);
    socket.on("close",()=>sockets.delete(socket));
    const lines=createInterface({input:socket});
    lines.on("error",onPipeError);
    lines.on("line",async line=>{
      try{
        const req=JSON.parse(line);
        frames.push(req);
        assert.equal(req.protocol_version,1);
        assert.equal(req.build_id,context.build);
        assert(native,"No game frame expected in discovery");
        const result=await native(req,socket);
        if(result!==undefined&&socket.writable&&!socket.destroyed)socket.write(JSON.stringify({
          protocol_version:1,request_id:req.request_id,...result})+"\n");
      }catch(error){failed.push(error);socket.destroy();}
    });
  });
  const context={base,root,frames,build:json(join(plugin,"unified.json")).build_id,
    game:handler=>native=handler,start,recover,check:()=>{if(failed.length)throw failed[0];}};
  function environment(mode) {
    const env={...process.env,STELLARIS_AI_TOOL_MODE:mode,STELLARIS_AI_ISOLATED_GOAL:"1"};
    for(const name of ["HOME","USERPROFILE","APPDATA","LOCALAPPDATA","TEMP","TMP","TMPDIR"]){
      env[name]=join(base,name);
      mkdirSync(env[name],{recursive:true});
    }
    for(const name of ["NODE_OPTIONS","NODE_PATH","NODE_DEBUG","NODE_EXTRA_CA_CERTS"])delete env[name];
    return env;
  }
  async function recover(lookup=false){
    const child=spawn(join(root,"runtime/node.exe"),[join(root,"Host-Control.mjs"),"--interactive"],
      {cwd:root,env:environment("full"),windowsHide:true,stdio:["pipe","pipe","pipe"]});
    clients.add(child);
    let output="",err="",sent=false;
    child.stdout.setEncoding("utf8");
    child.stdout.on("data",chunk=>{
      output+=chunk;
      if(!sent&&output.includes("Release to native AI [y/N]")){
        sent=true;child.stdin.end("Y\n");
      }
    });
    child.stderr.on("data",chunk=>err+=chunk);
    const timer=setTimeout(()=>child.kill(),30000);
    try{
      const [status]=await once(child,"close");
      assert.equal(status,0,output+err);
      assert(sent===!lookup&&output.includes("Handback confirmed."),output);
      return JSON.parse(output.match(/\{[^\r\n]*"confirmed":true[^\r\n]*\}/u)?.[0]??"null");
    }finally{clearTimeout(timer);clients.delete(child);}
  }
  async function start(mode="compact") {
    const env=environment(mode);
    const node=join(root,"runtime/node.exe");
    const child=spawn(node,[join(root,"mcp-server/dist/index.js")],{cwd:root,env,windowsHide:true,stdio:["pipe","pipe","pipe"]});
    clients.add(child);
    let stderr="",id=0;
    const waiters=new Map(),calls=[];
    child.stderr.setEncoding("utf8");
    child.stderr.on("data",chunk=>stderr=(stderr+chunk).slice(-4000));
    const exit=once(child,"close");
    child.on("close",()=>{
      clients.delete(child);
      for(const w of waiters.values())w.reject(failed[0]??Error("MCP exited unexpectedly. "+stderr));
      waiters.clear();
    });
    const lines=createInterface({input:child.stdout,crlfDelay:Infinity});
    lines.on("line",line=>{
      try{
        const body=JSON.parse(line);assert.equal(body.jsonrpc,"2.0");
        const w=waiters.get(body.id);
        assert(w,"Unsolicited stdout frame");
        waiters.delete(body.id);
        if(body.error)w.reject(Error(JSON.stringify(body.error)));
        else w.resolve({bytes:Buffer.byteLength(line)+1,result:body.result});
      }catch(error){failed.push(error);child.kill();}
    });
    const send=msg=>child.stdin.write(JSON.stringify({jsonrpc:"2.0",...msg})+"\n");
    async function request(method,params) {
      context.check();
      const key=++id;
      let timer;
      const pending=new Promise((resolve,reject)=>{
        timer=setTimeout(()=>reject(Error("No response to "+method+" "+key)),25000);
        waiters.set(key,{resolve,reject});
        send({id:key,method,params});
      });
      try{return await pending;}finally{clearTimeout(timer);}
    }
    const initialized=await request("initialize",{protocolVersion:"2025-03-26",capabilities:{},clientInfo:{name:"player-regression",version:"1"}});
    assert.equal(initialized.result.serverInfo.version,"1.0.0-"+context.build);
    send({method:"notifications/initialized"});
    const list=await request("tools/list",{});
    const tools=new Map(list.result.tools.map(t=>[t.name,t]));
    assert.equal(tools.size,list.result.tools.length);
    return {tools,mode,initialized,list,calls,pid:child.pid,
      peak:()=>Number(execFileSync("powershell.exe",["-NoProfile","-NonInteractive","-Command",
        "(Get-Process -Id "+Number(child.pid)+").PeakWorkingSet64"],{windowsHide:true,encoding:"utf8",timeout:15000}).trim()),
      async call(name,args={},allowError=false){
        const started=performance.now(),start=frames.length;
        assert(tools.has("ai_player_"+name),"Not public in "+mode+" mode: "+name);
        const {result,bytes}=await request("tools/call",{name:"ai_player_"+name,arguments:args});
        context.check();
        calls.push({name,bytes,ms:performance.now()-started,native:frames.length-start});
        if(!allowError){
          assert(!result.isError&&result.structuredContent,name+" "+JSON.stringify(result).slice(0,560));
        }
        return result.structuredContent??result;
      },
      async close(kill=false){
        if(kill)child.kill();else child.stdin.end();
        let timer;
        try{
          const [code]=await Promise.race([exit,new Promise((_,reject)=>{
            timer=setTimeout(()=>{child.kill();reject(Error("MCP shutdown timed out"));},8000);
          })]);
          if(!kill)assert.equal(code,0,stderr);
          context.check();
        }finally{clearTimeout(timer);}
        return stderr;
      }
    };
  }
  try {
    cpSync(plugin,root,{recursive:true,filter:src=>!/[\\/](logs|config)([\\/]|$)/i.test(src.slice(plugin.length))});
    const config=join(root,"mcp-server/protocol.json");
    const protocol=json(config);
    assert.equal(protocol.pipe_name,"stellaris_ai_player_bridge");
    writeFileSync(config,JSON.stringify({...protocol,pipe_name:pipe}));
    context.node=execFileSync(join(root,"runtime/node.exe"),["--version"],{encoding:"utf8",windowsHide:true}).trim();
    server.listen("\\\\.\\pipe\\"+pipe);
    await once(server,"listening");
    const result=await fn(context);
    context.check();
    return result;
  }finally{
    for(const child of clients)child.kill();
    for(const socket of sockets)socket.destroy();
    if(server.listening)await new Promise(resolve=>server.close(resolve));
    if(clients.size)await Promise.all([...clients].map(c=>once(c,"close")));
    assert(base.startsWith(resolve(folder))&&base!==resolve(folder));
    rmSync(base,{recursive:true,force:true,maxRetries:5,retryDelay:150});
  }
}
