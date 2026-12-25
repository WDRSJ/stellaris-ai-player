// DSH owns profile mutations, policy and activation. No model or GUI launch.
import {readFileSync, mkdirSync, existsSync, lstatSync, readdirSync, writeFileSync, realpathSync,
  renameSync, rmSync, rmdirSync} from 'node:fs';
import {dirname, join, resolve, isAbsolute} from 'node:path';
import {fileURLToPath} from 'node:url';
import {homedir} from 'node:os';
import {spawnSync} from 'node:child_process';
import {randomUUID} from 'node:crypto';
import {isDeepStrictEqual as same} from 'node:util';
const id='stellaris-ai-player',pkg='@local/stellaris-ai-player-mcp';
const root=realpathSync(dirname(fileURLToPath(import.meta.url))),logs=join(root,'logs'),dir=join(logs,'DSH-registration');
const status=join(logs,'DSH-status.json'),ownership=join(logs,'DSH-ownership.json');
const check=(ok,why)=>{if(!ok)throw Error(why);};
const eqPath=(a,b)=>resolve(a).toLowerCase()===resolve(b).toLowerCase();
function pathCheck(p,folder=false){
  const stat=lstatSync(p);
  check((folder?stat.isDirectory():stat.isFile())&&eqPath(realpathSync(p),p),'unsafe_path');
  return p;
}
const read=p=>readFileSync(pathCheck(p),'utf8').replace(/^\uFEFF/,'');
const json=p=>JSON.parse(read(p));
function directory(path,create=false){
  if(create&&!existsSync(path))mkdirSync(path);
  pathCheck(path,true);
}
function write(path,value,create=false){
  const text=JSON.stringify(value,null,2)+'\n';
  if(create){writeFileSync(path,text,{flag:'wx'});return;}
  if(existsSync(path))pathCheck(path);
  const next=path+'.'+randomUUID()+'.new';
  writeFileSync(next,text,{flag:'wx'});
  try{renameSync(next,path);}finally{rmSync(next,{force:true});}
}
function permission(){
  const ini=join(root,'config','stellaris_ai_player.ini');
  if(!existsSync(ini))return false;
  let section='';
  const values=[];
  for(const line of read(ini).toLowerCase().split(/\r?\n/)){
    const header=/^\s*\[([^\]]+)\]\s*$/.exec(line);
    if(header)section=header[1].trim();
    if(section==='mcp'&&/^\s*manage_dsh_registration\s*=/.test(line))
      values.push(line.split('=').slice(1).join('=').trim());
  }
  return values.length===1&&values[0]==='true';
}
function assemble(){
  const manifest=json(join(root,'stl-plugin.json')),meta=json(join(root,'unified.json'));
  const node=pathCheck(join(root,'runtime','node.exe')),entry=pathCheck(join(root,'mcp-server','dist','index.js'));
  // Older launcher manifests put the build before the player-facing text.
  const description=manifest.description;
  const sameBuild=typeof description==='string'&&
    (description.endsWith(' Build '+meta.build_id)||description.startsWith(meta.build_id+'. '));
  check(manifest.id===id&&sameBuild&&manifest.dll==='stellaris_ai_player.dll'&&
    lstatSync(pathCheck(join(root,manifest.dll))).size===meta.dll_bytes,'incomplete_install');
  const packageInfo={name:pkg,version:manifest.version,private:true,
    description:'Stellaris AI Player 的本地 MCP 服务连接。仅含配置，由已安装的 DSH MCP Manager 运行。',
    files:['cordis.patch.yml'],dsh:{bundle:{patch:'./cordis.patch.yml'}}};
  const row={id:'mcp-'+id,name:'@deepseek-ai/dsh-mcp-manager/server',
    config:{serverName:id,transport:'stdio',command:node,args:[entry]}};
  return {entry,build:meta.build_id,content:new Map([['package.json',packageInfo],['cordis.patch.yml',[{insert:[row]}]]])};
}
function stage(bundle,existing){
  directory(dir,!existing);
  check(readdirSync(dir).every(k=>bundle.content.has(k)),'foreign_bundle_content');
  for(const [name,value] of bundle.content){
    const path=join(dir,name);
    if(!existsSync(path)&&!existing)continue;
    const prior=json(path);
    const priorVersion=prior.version;
    if(name==='package.json')prior.version=value.version;
    check(same(prior,value),'bundle_changed');
    if(existing&&name==='package.json'&&priorVersion!==value.version)write(path,value);
  }
  for(const [name,value] of bundle.content){
    const path=join(dir,name);
    if(!existsSync(path))write(path,value,true);
  }
}
function desktopRunning(){
  const result=spawnSync(join(process.env.SystemRoot,'System32','tasklist.exe'),
    ['/FO','CSV','/NH','/FI','IMAGENAME eq DeepSeek Harness.exe'],
    {shell:false,windowsHide:true,encoding:'utf8',timeout:5000});
  check(result.status===0&&result.stdout.trim(),'desktop_state_unknown');
  return /"DeepSeek Harness\.exe"/i.test(result.stdout);
}
const validPid=n=>Number.isSafeInteger(n)&&n>0&&n<=0xffffffff;
function processImage(pid){
  if(!validPid(pid))return null;
  const result=spawnSync(join(process.env.SystemRoot,'System32','tasklist.exe'),
    ['/FO','CSV','/NH','/FI','PID eq '+pid],{shell:false,windowsHide:true,encoding:'utf8',timeout:3000});
  if(result.status!==0)return null;
  const row=/^"([^"]+)","([0-9]+)",/mu.exec(result.stdout);
  return row&&+row[2]===pid?row[1].toLowerCase():null;
}
function matchesGame(row,scope){
  return validPid(row.game_pid)&&['sp','host'].includes(row.game_role)&&
    typeof row.game_generation==='string'&&/^\d{1,20}$/u.test(row.game_generation)&&
    (!scope||scope.pid===row.game_pid&&scope.role===row.game_role&&scope.generation===row.game_generation);
}
function connectionFields(row,scope,desktop,closed=false){
  const replied=matchesGame(row,scope)&&Number.isSafeInteger(row.game_reply_ms)&&
    row.game_reply_ms>=row.initialized_ms&&row.game_reply_ms<=row.sampled_ms;
  const open=!closed&&row.game_pipe_open===true&&replied;
  // live_verified retains its registration-helper meaning. Waiting for a
  // gameplay request here would restart registration on an idle Desktop.
  return {live_verified:desktop&&!closed,desktop_verified:desktop&&!closed,game_verified:desktop&&open,
    mcp_initialized:!closed,mcp_link:row.link,mcp_pid:row.pid,mcp_parent_pid:row.parent_pid,
    client_identifies_dsh:row.client_identifies_dsh===true,desktop_parent_confirmed:desktop&&!closed,
    mcp_initialized_ms:row.initialized_ms,mcp_observed_ms:row.sampled_ms,
    game_process_confirmed:replied,game_pipe_open:open,game_reply_ms:replied?row.game_reply_ms:null};
}
// Called in the already selected stdio process on reply/disconnect, never
// through prepare(). Only the helper can establish the Desktop identity.
export function refreshDesktopStatus(row,closed=false){
  if(row.pid!==process.pid||row.parent_pid!==process.ppid||row.probe!==false||row.isolated_goal!==false||
     !row.client_identifies_dsh||(!closed&&!validPid(row.game_pid)))return true;
  directory(logs);
  const release=acquire(join(logs,'DSH-registration.lock'));
  if(!release)return false;
  try{
    const pid=row.game_pid??(closed&&existsSync(status)?json(status).game_pid:null);
    if(!validPid(pid))return true;
    const scope=row.game_pid===null?json(status):{pid,role:row.game_role,generation:row.game_generation};
    if(!['sp','host'].includes(scope.role))return true;
    for(const path of [join(logs,'DSH-status-'+pid+'.json'),status]){
      if(!existsSync(path))continue;
      const prior=json(path);
      if(prior.build!==row.build||prior.desktop_parent_confirmed!==true||prior.mcp_link!==row.link||
         prior.mcp_pid!==row.pid||prior.mcp_parent_pid!==row.parent_pid||
         prior.mcp_initialized_ms!==row.initialized_ms||prior.mcp_observed_ms>row.sampled_ms)continue;
      if((path!==status||prior.game_pid!==undefined)&&
         (prior.game_pid!==pid||prior.generation!==scope.generation||prior.role!==scope.role))continue;
      // A closed pipe may be the last notification after returning to the
      // menu. Clear its own record but never open it for a superseded world.
      if(row.game_pipe_open&&!currentRole(scope,row.build))break;
      write(path,{...prior,...connectionFields(row,scope,true,closed)});
    }
    return true;
  }finally{release();}
}
// A manually registered global Node can survive an in-place upgrade even
// though its old stdio server still checks the previous DLL build ID.
// Only the automatic host bootstrap can request a refresh. Desktop manages
// the replacement process itself, retaining the profile and the conversation.
export function idlePreviousBuild(row,build,scope){
  return !!scope&&['host','sp'].includes(scope.role)&&row.client_identifies_dsh===true&&
    row.probe===false&&row.isolated_goal===false&&row.game_pipe_open===false&&
    row.build!==build&&/^M5\.6-p0-\d{8}\.\d+$/u.test(row.build)&&
    (row.game_pid===null||validPid(row.game_pid)&&row.game_pid!==scope.pid);
}
function refreshPreviousBuild(row,scope,build){
  if(!activeRole(scope,build)||!idlePreviousBuild(row,build,scope))return false;
  // A heartbeat is not authority to stop a PID. Pin the process handle
  // before inspecting its parent, start time and exact single script
  // argument. No shell interpolation of paths, names or file contents.
  const script=String.raw`
$ErrorActionPreference='Stop'
$proc=Get-Process -Id ([int]$env:SAP_NODE_PID)
$null=$proc.Handle
$start=([DateTimeOffset]$proc.StartTime).ToUnixTimeMilliseconds()
$child=Get-CimInstance Win32_Process -Filter ('ProcessId='+$proc.Id)
if($child.Name -ne 'node.exe' -or $child.ParentProcessId -ne [int]$env:SAP_DESKTOP_PID -or
   (Get-Process -Id $child.ParentProcessId).ProcessName -ne 'DeepSeek Harness' -or
   !$child.ExecutablePath -or $start -gt [long]$env:SAP_INITIALIZED -or
   $start -lt ([long]$env:SAP_INITIALIZED - 120000)){exit 1}
$command=$child.CommandLine.Trim()
$entry=$env:SAP_ENTRY
$exact=$false
foreach($exe in @($child.ExecutablePath,'node','node.exe')){
  foreach($arg in @(('"'+$entry+'"'),$entry)){
    if($command -eq ('"'+$exe+'" '+$arg) -or $command -eq ($exe+' '+$arg)){$exact=$true}
  }
}
if(!$exact){exit 1}
$link=Get-Content -LiteralPath $env:SAP_LINK -Raw -Encoding UTF8 | ConvertFrom-Json
if($link.pid -ne $proc.Id -or $link.initialized_ms -ne [long]$env:SAP_INITIALIZED -or
   $link.game_pipe_open -ne $false -or $link.build -ne $env:SAP_OLD_BUILD -or
   $link.client_identifies_dsh -ne $true -or $link.probe -ne $false -or $link.isolated_goal -ne $false -or
   ($link.game_pid -and (Get-Process -Id $link.game_pid -ErrorAction SilentlyContinue)) -or
   $proc.HasExited){exit 1}
$proc.Kill()
`;
  const ep=pathCheck(join(root,'mcp-server','dist','index.js'));
  const ps=join(process.env.SystemRoot,'System32','WindowsPowerShell','v1.0','powershell.exe');
  const result=spawnSync(ps,['-NoProfile','-NonInteractive','-Command',script],{
    shell:false,windowsHide:true,timeout:8000,stdio:'ignore',env:{...process.env,
      SAP_NODE_PID:String(row.pid),SAP_DESKTOP_PID:String(row.parent_pid),SAP_ENTRY:ep,
      SAP_LINK:join(logs,'DSH-connections',row.link+'.json'),SAP_OLD_BUILD:row.build,
      SAP_INITIALIZED:String(row.initialized_ms)}});
  return result.status===0;
}
// A registration can be present while Desktop is offline, loading a stale
// build or using another Node path. Treat a client name alone as a hint.
function observedConnection(build,scope,auto){
  const out={live_verified:false,desktop_verified:false,game_verified:false,mcp_initialized:false,
    game_process_confirmed:false,game_pipe_open:false,game_reply_ms:null};
  try{
    const folder=join(logs,'DSH-connections');
    if(!existsSync(folder))return out;
    directory(folder);
    const now=Date.now(),observations=[],stale=[];
    for(const name of readdirSync(folder)){
      if(!/^[a-f0-9]{8}(?:-[a-f0-9]{4}){3}-[a-f0-9]{12}\.json$/u.test(name))continue;
      try{
        const file=join(folder,name),stat=lstatSync(file);
        if(!stat.isFile()||stat.size>1024||now-stat.mtimeMs>45000)continue;
        const row=json(file);
        if(row.schema!==1||row.link+'.json'!==name||
           !validPid(row.pid)||!validPid(row.parent_pid)||row.probe!==false||row.isolated_goal!==false||
           !Number.isSafeInteger(row.sampled_ms)||!Number.isSafeInteger(row.initialized_ms)||
           row.initialized_ms>row.sampled_ms||row.sampled_ms>now||now-row.sampled_ms>45000)continue;
        if(row.build===build)observations.push(row);
        else if(auto&&idlePreviousBuild(row,build,scope))stale.push(row);
      }catch{/* A closing transport may remove its own observation. */}
    }
    const rank=r=>(r.client_identifies_dsh===true?4:0)+(matchesGame(r,scope)?2:0)+(r.game_pipe_open===true?1:0);
    for(const row of observations.sort((a,b)=>rank(b)-rank(a)||b.sampled_ms-a.sampled_ms).slice(0,4)){
      if(processImage(row.pid)!=='node.exe')continue;
      const desktop=row.client_identifies_dsh===true&&processImage(row.parent_pid)==='deepseek harness.exe';
      if(!desktop&&out.mcp_initialized)continue;
      Object.assign(out,connectionFields(row,scope,desktop));
      if(desktop)break;
    }
    if(!out.live_verified&&stale.length===1)
      out.previous_mcp_refresh_requested=refreshPreviousBuild(stale[0],scope,build);
  }catch{/* Connection diagnostics cannot confer write authority. */}
  return out;
}
function acquire(lock){
  const token=randomUUID(),file=join(lock,token+'.json'),staging=join(logs,'.claim-'+token);
  const owned={package:pkg,pid:process.pid,token};
  mkdirSync(staging);
  let published=false;
  const claim=join(staging,token+'.json');
  try{
    write(claim,owned,true);
    try{renameSync(staging,lock);}
    catch(e){
      if(!['EEXIST','ENOTEMPTY','EACCES','EPERM'].includes(e.code))throw e;
      directory(lock);
      const entries=readdirSync(lock);
      if(entries.length!==1||!/^[a-f0-9-]{36}\.json$/u.test(entries[0]))return null;
      const prior=join(lock,entries[0]),owner=json(prior);
      if(owner.package!==pkg||!validPid(owner.pid)||owner.token+'.json'!==entries[0])return null;
      try{process.kill(owner.pid,0);return null;}catch(error){if(error.code!=='ESRCH')return null;}
      // Reclaim only the dead owner's exact claim. Never remove another
      // registration or a replacement lock published during recovery.
      try {
        if(!same(json(prior),owner))return null;
        rmSync(prior);rmdirSync(lock);renameSync(staging,lock);
      }catch{return null;}
    }
    published=true;
    return ()=>{if(same(json(file),owned)){rmSync(file);rmdirSync(lock);}};
  }finally{
    if(!published){rmSync(claim,{force:true});rmdirSync(staging);}
  }
}
function cli(desktop,home,action){
  // Exact installed dsh.cmd carrier, separate argv to preserve literal paths.
  const launcher=pathCheck(join(desktop,'DeepSeek Harness.exe'));
  const script=read(join(desktop,'resources','runtime','cli','bin','dsh.cmd'));
  const archive=pathCheck(join(desktop,'resources','app.asar'));
  check(script.includes('ELECTRON_RUN_AS_NODE=1')&&
    script.includes('app.asar\\dsh\\node_modules\\@deepseek-ai\\dsh-desktop-host\\lib\\cli.js'),'unknown_desktop_carrier');
  const args=['--expose-internals',join(archive,'dsh','node_modules','@deepseek-ai','dsh-desktop-host','lib','cli.js'),
    'plugin','--profile','desktop',action,'--config.offline=true','--config.ignore-scripts=true',
    action==='add'?'link:'+dir:pkg];
  const env=Object.fromEntries(Object.entries(process.env).filter(([name])=>
    /^(SystemRoot|windir|COMSPEC|PATHEXT|USERPROFILE|TEMP|TMP|LOCALAPPDATA|APPDATA|HOME|PATH|PNPM_HOME|XDG_CACHE_HOME|npm_config_store_dir)$/i.test(name)));
  Object.assign(env,{ELECTRON_RUN_AS_NODE:'1',DSH_HOME:home,npm_config_offline:'true',npm_config_ignore_scripts:'true'});
  return spawnSync(launcher,args,{cwd:root,shell:false,windowsHide:true,env,stdio:'ignore',timeout:45000}).status;
}
function unrelated(profile){
  const copy=structuredClone(profile);
  if(copy.dependencies){
    delete copy.dependencies[pkg];
    if(!Object.keys(copy.dependencies).length)delete copy.dependencies;
  }
  if(copy.dsh?.profile?.bundles)copy.dsh.profile.bundles=copy.dsh.profile.bundles.filter(x=>x!==pkg);
  if(copy.dsh?.profile?.bundles?.length===0)delete copy.dsh.profile.bundles;
  if(copy.dsh?.profile&&!Object.keys(copy.dsh.profile).length)delete copy.dsh.profile;
  if(copy.dsh&&!Object.keys(copy.dsh).length)delete copy.dsh;
  return copy;
}
function activated(profile,manifest){
  const spec=manifest.dependencies?.[pkg],bundles=manifest.dsh?.profile?.bundles??[];
  if(!spec?.startsWith('link:')||bundles.filter(x=>x===pkg).length!==1)return false;
  const installed=join(profile,'node_modules',pkg);
  return eqPath(resolve(profile,spec.slice(5)),dir)&&existsSync(installed)&&eqPath(realpathSync(installed),dir);
}
// Desktop watches this patch list. Preserve every byte outside our exact,
// tagged insertion. A user edit, a rewritten patch or an unfamiliar YAML
// container must not be normalized, duplicated or removed by the plugin.
const marker='# stellaris-ai-player managed desktop entry v1';
function liveEntry(bundle,patch,remove,canWrite,allowed){
  const raw=readFileSync(pathCheck(patch)),s=raw.toString('utf8');
  check(Buffer.from(s).equals(raw),'unrecognized_profile_encoding');
  const row=bundle.content.get('cordis.patch.yml')[0].insert[0];
  const e=s.includes('\r\n')?'\r\n':'\n';
  const text=[marker,'- insert:', '    - id: '+row.id,'      name: '+JSON.stringify(row.name),
    '      config: '+JSON.stringify(row.config),marker+' end',''].join(e);
  const i=s.indexOf(text);
  if(i>=0){
    if((i&&s[i-1]!=='\n')||(s.slice(0,i)+s.slice(i+text.length)).toLowerCase().includes(id))
      return 'managed_entry_conflict';
    if(!remove)return 'live_entry_present';
  }else{
    if(s.includes(marker))return 'managed_entry_changed';
    if(remove)return 'no_managed_registration';
    if(s.toLowerCase().includes(id))return 'existing_entry_review_path';
    // Only a plain top-level block sequence is eligible for live insertion.
    // Empty flow lists and multi-document YAML use the host CLI.
    if(!s.endsWith('\n')||!/^-[ \t]+(?:id|insert|remove|modify):/m.test(s)||
        s.replace(/^\uFEFF/,'').split(/\r?\n/).some(l=>!/^($|[ \t#]|- )/.test(l)))
      return 'desktop_must_be_closed';
  }
  if(!canWrite||!permission())return 'launcher_consent_required';
  const next=patch+'.stellaris-'+randomUUID()+'.tmp';
  writeFileSync(next,remove?s.slice(0,i)+s.slice(i+text.length):s+text,{flag:'wx'});
  try{
    check(allowed()&&permission(),'registration_scope_changed');
    check(readFileSync(pathCheck(patch)).equals(raw),'profile_changed');
    renameSync(next,patch);
  }finally{rmSync(next,{force:true});}
  return remove?'removed':'registered_live_patch';
}
function currentRole({pid,generation,role},build){
  try{return same(json(join(logs,'DSH-role-'+pid+'.json')),{role,pid,generation,build});}
  catch{return false;}
}
function activeRole(scope,build){
  if(!scope)return true;
  const {pid,generation,role}=scope;
  if(!['sp','host'].includes(role)||!validPid(pid)||pid!==process.ppid||
      !/^\d{1,20}$/u.test(generation)||processImage(pid)!=='stellaris.exe')return false;
  return currentRole(scope,build);
}
// The installed executable always supplies scope for --auto. The isolated
// development probe imports prepare() with a private profile and no game.
export function prepare(mode='--prepare',desktop=join(process.env.LOCALAPPDATA,'Programs','DeepSeek Harness'),running=desktopRunning,scope=null){
  check(['--prepare','--auto','--remove','--status'].includes(mode),'unsupported_mode');
  directory(logs,true);
  const lock=join(logs,'DSH-registration.lock');
  const release=acquire(lock);
  if(!release)return {state:'registration_busy'};
  const result={activated:false,live_verified:false};
  function done(state,extra={}){
    Object.assign(result,{state,checked_ms:Date.now()},extra);
    if(scope)Object.assign(result,{game_pid:scope.pid,role:scope.role,generation:scope.generation});
    if(result.build)Object.assign(result,observedConnection(result.build,scope,
      mode==='--auto'&&['existing_entry_reconnect','live_entry_present','already_registered',
        'registration_reconciled','existing_unmanaged_bundle'].includes(state)));
    // A finished helper from another game must not overwrite this game's state.
    if(scope&&result.build&&(state==='registration_scope_changed'||!currentRole(scope,result.build)))
      return {...result,state:'registration_scope_changed',game_verified:false,game_pipe_open:false,
        game_reply_ms:null,game_process_confirmed:false};
    if(scope)write(join(logs,'DSH-status-'+scope.pid+'.json'),result);
    write(status,result);
    return result;
  }
  try{
    const bundle=assemble();result.build=bundle.build;
    const allowed=()=>activeRole(scope,bundle.build);
    if(!allowed())return done('registration_scope_changed');
    const home=process.env.DSH_HOME?.trim()||join(homedir(),'.dsh');
    check(isAbsolute(home),'absolute_dsh_home_required');
    const profile=join(home,'profiles','desktop'),path=join(profile,'package.json');
    if(!existsSync(path)||!existsSync(join(profile,'cordis.patch.yml')))return done('initialize_desktop_first');
    directory(profile);
    const before=json(path),patches=['cordis.yml','cordis.patch.yml'].map(name=>join(profile,name));
    const texts=()=>patches.map(p=>existsSync(p)?read(p):'');
    const original=texts();
    const owned=existsSync(ownership)?json(ownership):null;
    const selected=activated(profile,before);
    const match=owned?.package===pkg&&owned.profile===profile&&owned.bundle===dir;
    const present=!!before.dependencies?.[pkg]||!!before.dsh?.profile?.bundles?.includes(pkg);
    const foreignManifest=JSON.stringify(unrelated(before)).toLowerCase().includes(id);
    const stable=()=>allowed()&&same(before,json(path))&&same(original,texts());
    if(owned&&!match)return done('different_registration_owner');
    if(owned?.pending){
      // A timeout, interrupted CLI or process exit is not a failed command.
      // Inspect manifest, bundle and symlink under the same owner, never replay.
      if(!stable()||foreignManifest||original.some(x=>x.toLowerCase().includes(id)))
        return done('prior_cli_conflict');
      if(owned.pending==='add'&&selected){
        if(mode!=='--status'){
          stage(bundle,true);
          if(!stable()||!activated(profile,json(path)))return done('prior_cli_conflict');
          write(ownership,{package:pkg,profile,bundle:dir,spec:before.dependencies[pkg]});
        }
        return done('registration_reconciled',{activated:true,recovered:'add',cli_repeated:false});
      }
      if(owned.pending==='remove'&&!present){
        try{lstatSync(join(profile,'node_modules',pkg));return done('remove_pending');}
        catch(e){if(e.code!=='ENOENT')throw e;}
        if(mode!=='--status')rmSync(ownership);
        return done('removed',{recovered:'remove',cli_repeated:false});
      }
      return done('prior_cli_result_unknown',{pending:owned.pending,cli_repeated:false});
    }
    if(!owned&&original[1].includes(marker)){
      if(present||foreignManifest||original[0].toLowerCase().includes(id))return done('managed_entry_conflict');
      const state=liveEntry(bundle,patches[1],mode==='--remove',mode==='--remove',stable);
      return done(state,{managed:'live_patch'});
    }
    if(original.some(x=>x.toLowerCase().includes(id))||foreignManifest){
      const normalized=original.join('\n')
        // YAML folds an unescaped physical line break to a space and joins
        // an escaped one without a space. Only used for path diagnostics.
        .replace(/\\\r?\n[ \t]+/gu,'').replace(/\r?\n[ \t]+/gu,' ')
        .replace(/\\+/g,'/').toLowerCase();
      const pointsHere=normalized.includes(bundle.entry.replaceAll('\\','/').toLowerCase());
      return done(pointsHere?'existing_entry_reconnect':'existing_entry_review_path',{managed:false});
    }
    if(!match&&present)return done('existing_unmanaged_bundle');
    if(match&&(!selected||owned.spec!==before.dependencies?.[pkg]))return done('owner_changed_or_removed');
    if(mode==='--remove'&&!match)return done('no_managed_registration');
    if(mode==='--status')return done(selected?'already_registered':'no_managed_registration',{activated:selected});
    stage(bundle,!!match);
    if(selected&&mode!=='--remove')return done('already_registered',{activated:true});
    if(mode==='--prepare'||!permission())return done('launcher_consent_required');
    if(running()){
      if(mode==='--remove'||match)return done('desktop_must_be_closed');
      check(stable(),'profile_changed');
      return done(liveEntry(bundle,patches[1],false,true,stable),{managed:'live_patch'});
    }
    check(stable()&&permission(),'profile_changed');
    const operation=mode==='--remove'?'remove':'add';
    write(ownership,{package:pkg,profile,bundle:dir,pending:operation,started_ms:Date.now()},!match);
    const code=cli(desktop,home,operation),after=json(path);
    if(!same(unrelated(before),unrelated(after))||!same(original,texts()))return done('profile_change_requires_review');
    if(code===null)return done('prior_cli_result_unknown',{pending:operation,cli_repeated:false});
    if(code!==0){
      if(same(before,after)){
        if(match)write(ownership,owned);else rmSync(ownership);
        return done('cli_declined',{cli_exit:code});
      }
      return done('cli_incomplete',{cli_exit:code});
    }
    if(operation==='remove'){
      if(after.dependencies?.[pkg]||after.dsh?.profile?.bundles?.includes(pkg))return done('remove_pending');
      rmSync(ownership);return done('removed');
    }
    if(!activated(profile,after))return done('activation_unconfirmed');
    write(ownership,{package:pkg,profile,bundle:dir,spec:after.dependencies[pkg]});
    return done('registered_restart_desktop',{activated:true});
  }catch(e){
    return done('blocked',{reason:/^[a-z_]{1,60}$/.test(e.message)?e.message:(e.code||'validation_failed')});
  }finally{release();}
}
if(process.argv[1]&&eqPath(fileURLToPath(import.meta.url),process.argv[1])){
  try{
    const [selected='--prepare',role,pid,generation,...extra]=process.argv.slice(2);
    const scope=selected==='--auto'?{role,pid:Number(pid),generation}:null;
    check(!extra.length&&(scope?validPid(scope.pid)&&typeof generation==='string'&&
      ['sp','host'].includes(role):role===undefined),'invalid_registration_scope');
    const outcome=prepare(selected,undefined,undefined,scope);
    console.log(JSON.stringify(outcome));
    if(selected==='--prepare'&&outcome.state==='launcher_consent_required')
      console.log('配置已准备，尚未注册。请在 DSH 中选择「插件 → 添加插件」审阅本地目录，或在启动器中同意管理后关闭 DSH 再进入游戏。\n'+dir);
    if(selected==='--auto'&&(['initialize_desktop_first','registration_busy','desktop_must_be_closed',
        'prior_cli_result_unknown','activation_unconfirmed','remove_pending','cli_incomplete'].includes(outcome.state)||
        !outcome.live_verified&&['registered_live_patch','live_entry_present','registered_restart_desktop',
          'already_registered','registration_reconciled','existing_entry_reconnect','existing_unmanaged_bundle'].includes(outcome.state)))
      process.exitCode=75;
    else if(outcome.state==='blocked')process.exitCode=1;
  }catch{console.error('Host-DSH startup failed');process.exitCode=1;}
}
