// U1. Use the production MCP registry, schemas, dispatch and original-order
// lookup. Only the game pipe is a fixture. No external repository is required.
import {test} from "node:test";
import assert from "node:assert/strict";
import {readFileSync} from "node:fs";
import {mkdtemp,rm} from "node:fs/promises";
import {tmpdir} from "node:os";
import {join} from "node:path";
import {Client} from "@modelcontextprotocol/sdk/client/index.js";
import {InMemoryTransport} from "@modelcontextprotocol/sdk/inMemory.js";
import {McpServer} from "@modelcontextprotocol/sdk/server/mcp.js";
import {registerTools} from "../dist/tools.js";
import {LiteRuntime} from "../dist/lite.js";
import {Continuity} from "../dist/continuity.js";
import {briefRead} from "../dist/response-page.js";
import {buildId} from "../dist/protocol.js";
import {playerMenu} from "../dist/player-menu.js";
import {actions} from "../dist/player-actions.js";
import {domainActions, businessGrantIssue, p0Invalid} from "../dist/p0.js";
import {unsupportedVariant} from "../dist/p0-business.js";

const scope = {session_id:"sp-18-41-1", player_id:"observer-sp-18-41-1-0-1"};
const outpost = {system_id:7, can_build_outpost:true, outpost_probe_fleet_id:0,
  outpost_native_valid:true, cost_complete:true, cost_raw:{alloys:7500000,influence:5000000,mod_rare:12500},
  outpost_effective_cost:{alloys:75,influence:50,mod_rare:0.125}, outpost_resource_deficit:{},
  restricted_by_empire:false};
const gameDate = "2201.02.01";
const ship = {fleet_id:0,native_valid:false,can_start:false,native_append_valid:true};
const body = {planet_id:0,surveyed:false,survey_check:{...ship,planet_id:0}};
const survey = {system_id:2,surveyed:false,survey_check:ship,planets:[body]};
const write = row => row.menu.filter(c=>!c.read_only);
const inspect = (call,params) => call("ai_player_get_status",{...scope,view:"records",
  inspect:[{method:"get_star_systems",params,menu:true}]});
async function checks(mode, run, paired){
  const server=new McpServer({name:"u1-actions",version:"1"});
  const client=new Client({name:"u1",version:"1"});
  const lite=new LiteRuntime({toolMode:"full"});
  const state={reads:[],writes:[],systems:[],ledger:new Map(),writable:true,held:false};
  const reply=(data,status="ok")=>({protocol_version:1,request_id:"u1",...scope,country_id:0,revision:5,
    game_date:gameDate,status,data:{session_generation:"1",build_id:buildId,...data}});
  const pipe={async request(method,args){
    args.beforeSend?.();
    const p=args.parameters??{};
    if(method==="get_session"){
      state.reads.push(method);
      return reply({mode:"singleplayer",is_multiplayer:false,is_human_controlled:false,
        writes_allowed:state.writable,writer_resumed:true,event_cursor:4,
        control_readback:{bound:true,mode:state.held?"full_control":"native",
          full_strategy:{country_id:0,generation:1,active:state.held,owner:state.held?"dsh":"native",
            fault:null,new_orders_allowed_by_strategy:state.held}}});
    }
    if(args.changesState){
      state.writes.push({method,params:p,id:args.operationId});
      if(method==="observe_empire")return reply({event_cursor:4,writes_allowed:true});
      if(method==="set_empire_control_mode"){
        state.held=p.mode==="full_control";
        return reply({operation_id:args.operationId,mode:p.mode,readback_confirmed:true});
      }
      assert.equal(state.held,true);
      assert.equal(state.writable,true);
      assert.equal(args.playerId,scope.player_id);
      assert.equal(args.sessionId,scope.session_id);
      const id=args.operationId;
      assert.ok(id && !state.ledger.has(id));
      if(state.settings&&["order_military_action","set_domain_control"].includes(method)){
        const row={operation_id:id,method,...p,submitted:true,operation_phase:"submitted",completion_confirmed:false};
        state.ledger.set(id,row);
        return reply(row);
      }
      assert.equal(method,"order_build_outpost");
      const quote=state.systems.find(r=>r.system_id===p.target_system_id);
      if(!quote?.can_build_outpost)return reply({operation_id:id,submitted:false,reason:"insufficient_resources"},"insufficient_resources");
      assert.equal(p.fleet_id,quote.outpost_probe_fleet_id);
      const row={operation_id:id,method,fleet_id:p.fleet_id,target_system_id:p.target_system_id,
        native_order_id:51,submitted:true,operation_phase:"submitted",completion_confirmed:false,
        charge_confirmed:false,cost_raw:quote.cost_raw};
      state.ledger.set(id,row);
      return reply(row);
    }
    state.reads.push(method);
    if(state.fixtures?.[method])return reply(state.fixtures[method]);
    if(method==="get_star_systems")return reply({systems:state.systems,offset:0,total_count:state.systems.length,
      next_offset:null,is_multiplayer:false,stop_requested:!!state.stop});
    if(method==="get_control_state"){
      const row=state.ledger.get(p.operation_id);
      return reply({operations:row?[row]:[],operation_count:row?1:0,more_operations:false});
    }
    throw Error("unexpected native request "+method);
  }};
  registerTools(server,paired?pairedPipe(state,paired):pipe,{toolMode:mode,logEnabled:false},lite);
  const [a,b]=InMemoryTransport.createLinkedPair();
  await Promise.all([server.connect(a),client.connect(b)]);
  const call=async(name,args)=>{
    const result=await client.callTool({name,arguments:args});
    assert.ok(result.structuredContent, JSON.stringify(result.content).slice(0,500));
    return result.structuredContent;
  };
  try{await run({state,call,client});}
  finally{lite.close();await Promise.all([server.close(),client.close()]);}
}
const participant={session_id:"mp-u1",player_id:"p0-mp-u1",country_id:0,p0:true};
const home={action:"set_home_base",fleet_id:0x1000001,starbase_id:0};
const restriction={action:"set_system_restriction",system_id:0,restricted:false,commit:true};
const preference={action:"auto_research",area:"physics",enabled:false,commit:true};
const scienceQuery={purpose:"science_tasks",system_id:0,science_fleet_id:5};
const tasks=["explore_astral_rift","initiate_cosmic_storm","sustain_cosmic_storm","send_gravity_snare"];
const scienceRows=()=>[{astral_rift_id:0},{planet_id:0},{planet_id:4,storm_id:0},{system_id:0,target_fleet_id:9}]
  .map((target,i)=>{
    const args={action:tasks[i],fleet_id:5,...target,commit:true};
    return {system_id:0,...args,...(i===3?{snare_design_id:0}:{}),arguments:args,native_valid:true,queue_modes:["append","replace"]};
  });
const patronChoices=()=>({patron_relations:[{relation_id:0,callings_readable:true,
  calling:{calling_key:"mod_calling",completed:false,native_valid:true},
  next_completion:{completion_key_id:5,completion_id:0,native_valid:true}}]});
function settingPages(){
  const slot=auto_research_enabled=>({auto_research_enabled,candidates:[],slot_state:"idle",candidate_readback_complete:true});
  return {
    get_fleets:{fleets:[{fleet_id:home.fleet_id,role:"military",controlled:true,owned:true,home_starbase_id:9}],total_count:1},
    get_military_ship_build_options:{rows:[{starbase_id:0,owned:true,controlled:true}],total_count:1},
    get_military_action:{...home,template_id:7,home_starbase_id:9,manual_template_before:false,
      manual_template_if_applied:false,currently_available:true,native_valid:true,arguments:home},
    get_star_systems:{systems:[{system_id:0,restricted_by_empire:true,restriction_check:{
      action:restriction.action,native_valid:true,submission_supported:true,arguments:restriction}}],total_count:1},
    get_research:{areas:{physics:slot(true),society:slot(false),engineering:slot(null)}}
  };
}
// Exercise the real host preflight, paired-read alias, durable original-order
// guard and recheck. The only substitute is the native pipe.
function pairedPipe(state,dir){
  const grants={
    order_military_action:{experiment_eligible:true,granted_actions:[home.action]},
    set_domain_control:{experiment_eligible:true,granted_actions:[restriction.action,preference.action]}
  };
  const pair=state.pair={role:"host",world_id:"u1-world",world_verified:true,owner_verified:true,
    members_verified:true,ai_verified:true,authorized:true,connection_verified:true,
    player_id:participant.player_id,country_id:0,a:1,b:2,c:0,hold_operation_id:"u1-hold",scope:"full_strategy",
    control_version:5,hold_confirmed:true,granted_methods:Object.keys(grants),actions:grants};
  return {continuity:new Continuity(dir),async request(method,args){
    const p=args.parameters??{},id=args.operationId;
    const reply=(data,alias=false)=>({protocol_version:1,request_id:"u1",revision:5,status:"ok",
      ...participant,game_date:gameDate,player_id:alias?"paired-read-"+participant.session_id:participant.player_id,
      data:{build_id:buildId,session_generation:"1",mode:"multiplayer",is_multiplayer:true,
        ...(alias?{experiment:"paired_read",writes_allowed:false}:{experiment:"p0",p0:structuredClone(pair)}),...data}});
    args.beforeSend?.();
    if(!args.changesState)state.reads.push(method);
    if(method==="get_session")return reply({});
    assert.equal(args.sessionId,participant.session_id);
    if(method==="get_control_state"){
      assert.equal(args.playerId,participant.player_id);
      if(p.inspect_method)return reply({inspected_action:{method:p.inspect_method,build_id:buildId,
        implemented:true,profile:"4.6.2-6B12A621",...pair.actions[p.inspect_method]}});
      return reply({operation_id:p.operation_id,operation:state.ledger.get(p.operation_id)});
    }
    if(!args.changesState){
      assert.equal(args.playerId,"paired-read-"+participant.session_id);
      assert.ok(state.fixtures[method],method);
      return reply(structuredClone(state.fixtures[method]),true);
    }
    assert.equal(args.playerId,participant.player_id);
    assert.ok(id&&!state.ledger.has(id));
    assert.equal(p.expected_world_id,pair.world_id);
    assert.equal(p.expected_control_version,pair.control_version);
    assert.equal(p.confirm,true);
    state.writes.push({method,params:p,id});
    const operation={method,operation_id:id,action:p.action,submitted:true,operation_phase:"submitted"};
    state.ledger.set(id,operation);
    return reply({operation_id:id,operation,submitted:true});
  }};
}
async function settingPage(call,who,method,params={}){
  const data=await call("ai_player_get_status",{...who,view:"records",inspect:[{method,params,menu:true}]});
  const page=data.data.replies?.[0];
  assert.equal(page?.status,"ok",JSON.stringify(data).slice(0,620));
  return page;
}
const settingCard=(row,action)=>row.menu.find(c=>!c.read_only&&c.params.action===action);
async function settingCards(call,who){
  const military=await settingPage(call,who,"get_military_action",home);
  const systems=await settingPage(call,who,"get_star_systems",{system_id:0,detail:true});
  const research=await settingPage(call,who,"get_research");
  return [settingCard(military.rows[0],home.action),settingCard(systems.rows[0],restriction.action),
    settingCard(research.slots.physics,preference.action)];
}
async function rows(call,params){
  const r=await inspect(call,params);
  assert.equal(r.status,"ok",JSON.stringify(r).slice(0,600));
  const page=r.data.replies[0];
  assert.equal(page.status,"ok",JSON.stringify(page).slice(0,550));
  return page.rows;
}
test("U1.outpost.quote matches constructor and preserves every raw resource",async()=>{
  await checks("compact",async({call,state})=>{
    state.systems=[outpost];
    const params={purpose:"outpost",constructor_fleet_id:0};
    const [row]=await rows(call,params);
    assert.equal(row.restricted_by_empire,false);
    const [candidate]=write(row);
    assert.deepEqual(candidate.params,{fleet_id:0,target_system_id:7});
    assert.equal(candidate.op,"outpost");
    assert.deepEqual(candidate.evidence.cost_raw,outpost.cost_raw);
    assert.equal(candidate.evidence.cost_complete,true);
    assert.equal(candidate.evidence.outpost_probe_fleet_id,0);
    state.stop=true;
    assert.equal(write((await rows(call,params))[0]).length,0);
    assert.deepEqual(state.writes,[]);
  });
});
test("U1.outpost.unknown, missing detail, stale or rejected quote cannot issue a card",async()=>{
  await checks("full",async({call,state})=>{
    const params={purpose:"outpost",constructor_fleet_id:0};
    for(const patch of [{can_build_outpost:null},{can_build_outpost:false},{outpost_probe_fleet_id:1},
      {outpost_native_valid:false},{cost_raw:null},{cost_complete:false},{detail_omitted:true},
      {submission_supported:false}]){
      state.systems=[{...outpost,...patch}];
      const [row]=await rows(call,params);
      assert.equal(write(row).length,0,JSON.stringify(patch));
      assert.ok(row.menu.some(c=>c.read_only));
    }
    assert.deepEqual(state.writes,[]);
  });
});
test("U1.survey.append preserves independent body and system checks without a replacement",async()=>{
  await checks("compact",async({state,call})=>{
    const params={system_id:2,detail:true,science_fleet_id:0};
    state.systems=[survey];
    const [row]=await rows(call,params);
    assert.deepEqual(write(row).map(c=>c.params),[
      {fleet_id:0,target_system_id:2,append_queue:true},
      {fleet_id:0,target_system_id:2,planet_id:0,append_queue:true}]);
    for(const c of write(row)){
      assert.ok(c.missing.includes("operation_id"));
      assert.equal(c.evidence.native_append_valid,true);
      assert.equal(c.evidence.native_valid,false);
    }
    for(const patch of [{fleet_id:9},{native_append_valid:null},{submission_supported:false}]){
      state.systems=[{...survey,survey_check:{...ship,...patch},planets:[{...body,survey_check:{...body.survey_check,...patch}}]}];
      assert.deepEqual(write((await rows(call,params))[0]),[],JSON.stringify(patch));
    }
    state.systems=[{...survey,survey_check:{...ship,native_valid:true},planets:[{...body,survey_check:{...body.survey_check,planet_id:55}}]}];
    assert.deepEqual(write((await rows(call,params))[0]).map(c=>c.params),
      [{fleet_id:0,target_system_id:2,append_queue:true}]);
  });
});
test("U1.survey.grants filter queue append separately from ordinary survey",()=>{
  const method="order_survey";
  const shape=Object.fromEntries(["action","fleet_id","target_system_id","planet_id","append_queue"].map(k=>[k,{isOptional:()=>true}]));
  const menu=(methods,override={})=>playerMenu("get_star_systems","systems",survey,{science_fleet_id:0},
    tool=>({tool}),key=>key===method?shape:undefined,true,false,{scope:"full_strategy",granted_methods:methods,
      hold_confirmed:true,business_ready:true,connection_verified:true,actions:{order_survey:{granted_actions:["survey"]}},...override});
  assert.equal(menu([method,"append_fleet_orders"]).length,2);
  assert.deepEqual(menu([method]),[]);
  assert.deepEqual(menu(["append_fleet_orders"]),[]);
  for(const patch of [{hold_confirmed:false},{business_ready:false},{connection_verified:false},
      {actions:{order_survey:{granted_actions:["research_anomaly"]}}},{release_operation_id:"stopped"}])
    assert.deepEqual(menu([method,"append_fleet_orders"],patch),[]);
  const automation_options=["special_projects","mining_stations","observation_posts"];
  const builder=methods=>playerMenu("get_fleets","fleets",{fleet_id:0,role:"constructor",automation_options,
    native_order_count:1},{},tool=>({tool}),key=>key===method?{...shape,replace_current:shape.append_queue}:undefined,
    true,false,{scope:"full_strategy",granted_methods:methods,actions:{order_survey:{granted_actions:["auto_survey"]}}});
  const grant=[method,"auto_survey","append_fleet_orders"];
  assert.deepEqual(builder(grant.slice(0,2)),[]);
  assert.deepEqual(builder([method,"append_fleet_orders"]),[]);
  const cards=builder(grant);
  assert.equal(cards.length,1);
  assert.deepEqual(cards[0].params,{fleet_id:0,action:"auto_survey",append_queue:true});
  assert.deepEqual(cards[0].evidence.automation_options,automation_options);
  assert.ok(cards[0].missing.includes("automation_options"));
});
test("U1.outpost.order observes, holds, rechecks price, submits and looks up the same ID",async()=>{
  await checks("compact",async({call,state})=>{
    state.systems=[outpost];
    const args={...scope,mode:"full_control",scope:"full_strategy",country_id:0,operation_id:"hold-u1",confirm:true};
    const observe=await call("ai_player_observe_empire",{session_id:scope.session_id,country_id:0});
    assert.equal(observe.status,"ok");
    const held=await call("ai_player_set_empire_control_mode",args);
    assert.equal(held.status,"ok",JSON.stringify(held).slice(0,500));
    const params={constructor_fleet_id:0,purpose:"outpost"};
    const [card]=write((await rows(call,params))[0]);
    const submit=operation_id=>call(card.tool,{...scope,op:card.op,...card.params,operation_id});
    state.systems=[{...outpost,can_build_outpost:false}];
    const stale=await submit("gone");
    assert.equal(stale.data.submitted,false);
    assert.equal(state.ledger.size,0);
    state.systems=[outpost];
    const id="outpost-u1";
    const result=await submit(id);
    assert.equal(result.status,"ok",JSON.stringify(result).slice(0,600));
    const lookup=()=>call("ai_player_control",{...scope,op:"state",operation_id:id});
    const [pending]=(await lookup()).data.operations;
    assert.equal(pending.completion_confirmed,false);
    assert.equal(pending.charge_confirmed,false);
    assert.deepEqual(pending.cost_raw,outpost.cost_raw);
    Object.assign(state.ledger.get(id),{operation_phase:"completed",completion_confirmed:true,
      charge_confirmed:true,charge_count:1,charge_raw:outpost.cost_raw,completion_basis:"finished_starbase_and_system_ownership"});
    const [done]=(await lookup()).data.operations;
    assert.equal(done.operation_id,id);
    assert.equal(done.native_order_id,pending.native_order_id);
    assert.equal(done.completion_confirmed,true);
    assert.equal(done.charge_count,1);
    assert.deepEqual(done.charge_raw,outpost.cost_raw);
    assert.equal(state.writes.filter(x=>x.id===id).length,1);
    const before=state.writes.length;
    state.writable=false;
    const denied=await submit("after-revoke");
    assert.notEqual(denied.status,"ok");
    assert.equal(state.writes.length,before);
    assert.ok(state.reads.includes("get_session"));
  });
});

test("U1.discovery each domain action lists its own candidate source in both registries",async()=>{
  for(const mode of ["compact","full"])await checks(mode,async({state,call,client})=>{
    const exported=new Set((await client.listTools()).tools.map(x=>x.name));
    const byName=new Map();
    for(const [action,required] of Object.entries(domainActions)){
      const query={method:"set_domain_control",action};
      const res=await call("ai_player_get_status",{discover:query});
      assert.equal(res.status,"ok",action);
      const [detail]=res.data.routes;
      assert.equal(detail.action,action);
      assert.deepEqual(detail.required,required);
      assert.equal(detail.read_only,false);
      assert.equal(detail.singleplayer.commit,true);
      assert.equal(detail.multiplayer.confirm,true);
      assert.equal(detail.multiplayer.p0,true);
      assert.ok(exported.has(detail.tool),action);
      for(const field of required)assert.ok(Object.hasOwn(detail.parameters,field),action+"/"+field);
      const candidate=actions[action]?.refresh({}).method;
      if(candidate)assert.ok(detail.reads.includes(candidate),action+" lacks "+candidate);
      if(action==="auto_ship_design")assert.deepEqual(detail.reads,["get_ship_designs"]);
      if(["cancel_queue","raise_queue","lower_queue"].includes(action)){
        assert.deepEqual(detail.queue_sources.map(x=>x.fields??x.params.category??x.params.section??x.params.queued_items),
          ["queue","recruitment_queue.items","build_queue","shipyard_queue",true]);
        for(const source of detail.queue_sources) assert.ok(detail.reads.includes(source.method));
      }else assert.ok(detail.reads.length>=1&&detail.reads.length<=3,action+" must give specific discovery help");
      for(const read of detail.reads){
        if(!byName.has(read)){
          const reply=await call("ai_player_get_status",{discover:{method:read}});
          byName.set(read,reply.data.routes[0]);
        }
        const route=byName.get(read);
        assert.equal(route.method,read);
        assert.equal(route.read_only,true);
        assert.ok(exported.has(route.tool),read);
        if(action==="auto_research"||action==="set_system_restriction")
          assert.ok(route.related_writes.some(v=>v.method==="set_domain_control"),read);
      }
    }
    assert.deepEqual(state.reads,[]);
    assert.deepEqual(state.writes,[]);
  });
});


test("U1.missions missing probes, collection and excavation respect the selected queue mode",async()=>{
  const schemas=new Map();
  await checks("full",async({client})=>{
    for(const tool of (await client.listTools()).tools){
      const spec=tool.inputSchema;
      schemas.set(tool.name.replace(/^ai_player_/,""),Object.fromEntries(
        Object.keys(spec.properties).map(k=>[k,{isOptional:()=>!spec.required?.includes(k)}])));
    }
  });
  const menu=(method,list,row,p,paired=false,policy)=>playerMenu(method,list,row,p,
    tool=>({tool}),name=>schemas.get(name),paired,false,policy);
  const missing=menu("get_star_systems","systems",{system_id:0,surveyed:false},{});
  assert.ok(missing.some(x=>x.read_only&&x.missing?.includes("science_fleet_id")));
  assert.equal(missing.filter(x=>!x.read_only).length,0);
  const tasks=[
    ["get_star_systems","systems",{system_id:7,collect_data_available:true,project_id:0,
      collect_data_check:{...ship,native_replace_valid:true}}, {purpose:"projects",science_fleet_id:0},"collect_data",2],
    ["get_situations","archaeological_sites",{...ship,site_id:7,
      arguments:{action:"excavate_site",site_id:7,fleet_id:0}},{science_fleet_id:0},"excavate_site",1]
  ];
  for(const [m,l,r,p,action,n] of tasks){
    const options=write({menu:menu(m,l,r,p)});
    assert.equal(options.length,n,action);
    assert.ok(options[0].params.append_queue);
    if(n===2)assert.ok(options[1].params.replace_current);
    for(const c of options){
      assert.equal(c.params.action,action);
      assert.equal(c.evidence.native_valid,false);
      assert.equal(c.params.fleet_id,0);
      assert.equal(c.params.commit,true);
      assert.equal(c.evidence[c.params.append_queue?"native_append_valid":"native_replace_valid"],true);
      assert.ok(!c.params.append_queue||!c.params.replace_current);
    }
    assert.deepEqual(write({menu:menu(m,l,r,{...p,science_fleet_id:4})}),[]);
  }
  const deficit={...outpost,outpost_resource_deficit:{mod_rare:0.05}};
  const cards=paired=>write({menu:menu("get_star_systems","systems",deficit,{constructor_fleet_id:0},paired,
    {scope:"full_strategy",granted_methods:["order_build_outpost"],business_ready:true,hold_confirmed:true,connection_verified:true})});
  assert.equal(cards(false).length,1);
  assert.deepEqual(cards(false)[0].evidence.outpost_resource_deficit,deficit.outpost_resource_deficit);
  assert.equal(cards(true).length,0);
});

test("U1.settings sparse reads keep false flags, zero home, and own archive evidence",async()=>{
  await checks("compact",async({call,state})=>{
    const slot={slot_state:"idle",candidate_readback_complete:true,candidates:[],auto_research_enabled:false};
    const specimen={specimen_key:"sample",own_exhibit:{exhibit_id:0,location:"storage",activated:false}};
    state.fixtures={
      get_research:{areas:{physics:slot,society:{...slot,auto_research_enabled:true},engineering:{...slot,auto_research_enabled:null}}},
      get_fleets:{fleets:[{fleet_id:7,controlled:true,home_starbase_id:0,automation_group:0,automation_keys:[],
        automation_key_options:["build","build/rare"],automation_options:["mining_stations","observation_posts"],
        native_orders:[{native_order_id:0,automation_options:["observation_posts"]}]}],total_count:1},
      get_diplomatic_actions:{actions:[specimen],trade_side:"give",trade_clause:"specimens",own_specimen_auto_buy:false,total_count:1}
    };
    const inspect=async(method,params)=>{
      const result=await call("ai_player_get_status",{...scope,view:"records",inspect:[{method,params}]});
      const page=result.data.replies[0];
      assert.equal(page.status,"ok",JSON.stringify(page).slice(0,600));
      return page;
    };
    const research=await inspect("get_research",{});
    assert.deepEqual(Object.values(research.slots).map(x=>x.auto_research_enabled),[false,true,null]);
    const fleet=await inspect("get_fleets",{fleet_id:7,detail:true});
    assert.equal(fleet.rows[0].home_starbase_id,0);
    for(const key of ["automation_group","automation_keys","automation_options","automation_key_options","native_orders"])
      assert.deepEqual(fleet.rows[0][key],state.fixtures.get_fleets.fleets[0][key],key);
    const defaults=settingCard((await settingPage(call,scope,"get_fleets",{fleet_id:7,detail:true})).rows[0],"set_fleet_automation");
    assert.equal(defaults.params.automation_group,0);
    assert.ok(defaults.missing.includes("automation_keys"));
    assert.deepEqual(defaults.evidence.automation_keys,[]);
    assert.deepEqual(defaults.evidence.automation_key_options,["build","build/rare"]);
    const archive=await inspect("get_diplomatic_actions",{action:"action_offer_trade_deal",
      trade_clause:"specimens",target_country_id:7,trade_side:"give"});
    assert.equal(archive.own_specimen_auto_buy,false);
    assert.deepEqual(archive.rows[0].own_exhibit,specimen.own_exhibit);
    assert.deepEqual(state.writes,[]);
  });
});

test("U1.menu offers collection changes with zero rows and preserves selected order identity",async()=>{
  await checks("compact",async({state,call})=>{
    state.fixtures={
      get_fleets:{templates:[],total_count:0,can_create_fleet_template:true},
      get_government:{exhibits:[],auto_buy:false,auto_culling:true,culling_categories:[{ship_category_key:"mod",enabled:false}]},
      get_situations:{items:[{project_id:0,native_research_queued:true},{project_id:1,native_research_queued:false}]}
    };
    const templates=await settingPage(call,scope,"get_fleets",{role:"templates"});
    assert.deepEqual(templates.rows,[]);
    assert.equal(templates.collection_menu[0].params.action,"create_fleet_template");
    const archive=await settingPage(call,scope,"get_government",{archive:true});
    assert.deepEqual(archive.collection_menu.map(c=>[c.params.action,c.params.ship_category_key,c.params.enabled]),[
      ["configure_auto_culling",undefined,false],["configure_auto_culling","mod",true],["configure_auto_buy",undefined,true]]);
    state.fixtures.get_government=patronChoices();
    const patron=(await settingPage(call,scope,"get_government",{civic_targets:true})).rows[0];
    assert.equal(settingCard(patron,"reject_calling").params.calling_key,"mod_calling");
    assert.equal(settingCard(patron,"confirm_calling_completion").params.completion_id,0);
    assert.equal(settingCard(patron,"confirm_calling_completion").params.completion_key_id,5);
    const projects=await settingPage(call,scope,"get_situations",{projects:true});
    assert.equal(settingCard(projects.rows[0],"cancel_special_project").params.project_id,0);
    assert.equal(settingCard(projects.rows[1],"cancel_special_project"),undefined);
    const cancel={fleet_id:5,action:"cancel",commit:true,native_order_id:1008};
    state.fixtures.get_fleets={fleets:[{fleet_id:5,role:"science",controlled:true,owned:true,
      native_orders:[{native_order_id:1008,cancel_method:"order_fleet_move",cancel_arguments:cancel}]}]};
    const fleet=await settingPage(call,scope,"get_fleets",{fleet_id:5,detail:true});
    const card=settingCard(fleet.rows[0],"cancel");
    assert.equal(card.params.native_order_id,1008);
    assert.equal(card.op,"move");
    const systems=scienceRows();
    state.fixtures.get_star_systems={offset:0,window_id:"science",systems:[...systems,{...systems[2],storm_id:1},{...systems[3],native_valid:false}]};
    const options=await settingPage(call,scope,"get_star_systems",scienceQuery);
    assert.deepEqual(options.rows.map(r=>write(r).map(c=>c.params.queue_mode)),[...tasks.map(()=>["append","replace"]),[],[]]);
    for(const [i,row] of options.rows.slice(0,4).entries()){
      const params=settingCard(row,tasks[i]).params;
      for(const [k,v] of Object.entries(systems[i].arguments))assert.equal(params[k],v,k);
    }
    assert.deepEqual(state.writes,[]);
  });
});

test("U1.settingsMenu vivarium and rift actions preserve zero ids and archived targets",async t=>{
  const phase={event_instance_id:18,selection_available:true,options:[
    {option_index:0,selection_kind:"resolve",allowed:true},{option_index:1,selection_kind:"resolve",allowed:false}
  ]};
  const rift={astral_rift_id:0,pending_choices:[phase]};
  await checks("compact",async({state,call})=>{
    state.fixtures={
      get_government:{vivarium_available:true,vivarium_count:2,vivarium_capacity:10,vivarium_used:3,
        vivarium_critters:[{vivarium_critter_id:0,can_cull:true,ship_category_key:"mod_fauna",category_auto_culling:true},{vivarium_critter_id:1,can_cull:false}]},
      get_situations:{astral_rifts:[rift]}
    };
    const zoo=await settingPage(call,scope,"get_government",{archive:"vivarium"});
    assert.equal(zoo.vivarium_used,3);
    assert.equal(settingCard(zoo.rows[0],"cull_vivarium_critter").params.vivarium_critter_id,0);
    const toggle=settingCard(zoo.rows[0],"configure_auto_culling");
    assert.equal(toggle.params.ship_category_key,"mod_fauna");
    assert.equal(toggle.params.enabled,false);
    assert.deepEqual(write(zoo.rows[1]),[]);
    const read=async()=>write((await settingPage(call,scope,"get_situations",{astral_rifts:true,astral_rift_id:0})).rows[0]);
    assert.deepEqual((await read()).map(c=>c.params),[{astral_rift_id:0,event_instance_id:18,option_index:0}]);
    phase.selection_available=false;
    assert.deepEqual(await read(),[]);
    assert.deepEqual(state.writes,[]);
  });
  const dir=await mkdtemp(join(tmpdir(),"sap-u1-rift-"));
  t.after(()=>rm(dir,{recursive:true,force:true,maxRetries:5}));
  await checks("compact",async({state,call})=>{
    state.fixtures={get_situations:{astral_rifts:[rift]}};
    Object.assign(phase,{selection_available:true,site_stage:"archive"});
    state.pair.granted_methods.push("resolve_event");
    const action=state.pair.actions.resolve_event={experiment_eligible:true,site_choices:false,rift_choices:true};
    const read=async()=>write((await settingPage(call,participant,"get_situations",{astral_rifts:true,astral_rift_id:0})).rows[0]);
    const [card]=await read();
    assert.deepEqual(card.params,{astral_rift_id:0,event_instance_id:18,option_index:0,site_stage:"archive"});
    Object.assign(action,{site_choices:true,rift_choices:false});
    assert.deepEqual(await read(),[]);
    assert.deepEqual(state.writes,[]);
  },dir);
});

test("U1.settingsMenu full IDs, native availability and literal booleans gate each candidate",async()=>{
  await checks("compact",async({state,call})=>{
    state.fixtures=settingPages();
    const preview=async()=>settingCard((await settingPage(call,scope,"get_military_action",home)).rows[0],home.action);
    const system=async()=>settingCard((await settingPage(call,scope,"get_star_systems",{system_id:0})).rows[0],restriction.action);
    const fleet=await settingPage(call,scope,"get_fleets",{fleet_id:home.fleet_id,detail:true});
    const fromFleet=fleet.rows[0].menu.find(c=>c.params.action===home.action);
    assert.ok(fromFleet.read_only&&fromFleet.missing.includes("starbase_id"));
    const yard=await settingPage(call,scope,"get_military_ship_build_options",{starbase_management:true});
    const fromYard=yard.rows[0].menu.find(c=>c.params.action===home.action);
    assert.ok(fromYard.read_only&&fromYard.missing.includes("fleet_id"));
    assert.equal(fromYard.params.starbase_id,0);
    const quote=state.fixtures.get_military_action;
    assert.equal((await preview()).evidence.manual_template_before,false);
    for(const mismatch of [{native_valid:false},{currently_available:false},{home_starbase_id:0},{template_id:null},
      {arguments:null},{manual_template_if_applied:true},{arguments:{...home,starbase_id:1}},
      {fleet_id:1},{arguments:{...home,fleet_id:1}}]){
      state.fixtures.get_military_action={...quote,...mismatch};
      assert.equal(await preview(),undefined,JSON.stringify(mismatch));
    }
    state.fixtures.get_military_action={...quote,home_starbase_id:null};
    assert.deepEqual((await preview()).params,home);
    const row=state.fixtures.get_star_systems.systems[0],valid=row.restriction_check;
    assert.equal((await system()).evidence.restricted_by_empire,true);
    for(const check of [null,{...valid,native_valid:null},{...valid,submission_supported:false},
      {...valid,arguments:{...restriction,restricted:true}},{...valid,arguments:{...restriction,system_id:1}}]){
      row.restriction_check=check;
      assert.equal(await system(),undefined);
    }
    row.restriction_check=valid;
    row.restricted_by_empire=null;
    assert.equal(await system(),undefined);
    const {slots}=await settingPage(call,scope,"get_research");
    assert.equal(settingCard(slots.physics,preference.action).params.enabled,false);
    assert.equal(settingCard(slots.society,preference.action).params.enabled,true);
    assert.equal(settingCard(slots.engineering,preference.action),undefined);
    assert.deepEqual(state.writes,[]);
  });
});
test("U1.settingsInvalid reject ambiguous settings before I/O and retain legacy domain controls",async()=>{
  assert.equal(p0Invalid("set_domain_control",{...scope,domain:"military",enabled:false}),undefined);
  assert.equal(p0Invalid("set_domain_control",{...scope,domain:"military",enabled:true,area:"physics"}),"domain_action_fields_mismatch");
  for(const d of [home,restriction,preference]){
    const method=d===home?"order_military_action":"set_domain_control";
    assert.ok(unsupportedVariant(method,d,{supported_actions:[d.action]}));
    assert.ok(businessGrantIssue(method,d,undefined));
    assert.ok(p0Invalid(method,{...participant,...d,operation_id:"unconfirmed"}));
  }
  await checks("full",async({state,client})=>{
    const invalid=async(method,params)=>{
      const r=await client.callTool({name:"ai_player_"+method,arguments:params});
      assert.ok(r.isError||r.structuredContent?.status==="invalid_request",JSON.stringify(params));
    };
    for(const who of [scope,participant]){
      const writer={...who,operation_id:"invalid",...(who.p0?{confirm:true}:{})};
      for(const patch of [{starbase_id:undefined},{starbase_id:0xffffffff},{starbase_id:-1},{starbase_id:"0"},
          {fleet_id:undefined},{append_queue:false},{action:"repair"},{construction_queue_id:9},{target_fleet_id:1}]){
        await invalid("get_military_action",{...who,...home,...patch});
        await invalid("order_military_action",{...writer,...home,...patch});
      }
      for(const spec of [{...preference,area:"all"},{...preference,area:undefined},{...preference,enabled:undefined},
          {action:"set_fleet_automation",commit:true,automation_group:0,automation_keys:["a","a"]},
          {action:"set_fleet_automation",commit:true,automation_group:0,automation_keys:["a/b/c"]},
          {action:"set_fleet_automation",commit:true,automation_group:0,automation_keys:["a/b","a"]},
          {action:"set_fleet_automation",commit:true,automation_group:0},
          {...preference,enabled:"false"},{...preference,commit:false},{...preference,domain:"military"},
          {...preference,restricted:false},{...restriction,system_id:0xffffffff},{...restriction,system_id:undefined},
          {...restriction,restricted:undefined},{...restriction,restricted:1},{...restriction,commit:undefined},
          {...restriction,enabled:true},{...restriction,area:"physics"}])
        await invalid("set_domain_control",{...writer,...spec});
    }
    assert.deepEqual(state.writes,[]);
    assert.deepEqual(state.reads,[]);
  });
});
test("U1.settingsReceipts brief readback retains before, after and unrelated-state proof",()=>{
  const evidence=[
    {method:"order_military_action",...home,previous_home_starbase_id:3,home_starbase_id:0,template_id:4,
      manual_template_before:false,manual_template:false,manual_template_unchanged:true,
      template_quantities_unchanged:true,queued_items_unchanged:true,same_frame_readback:true},
    {method:"set_domain_control",effect:{action:restriction.action,system_id:0,previous_restricted:true,
      restricted:false,other_restrictions_preserved:true}},
    {method:"set_domain_control",effect:{action:"set_fleet_automation",automation_group:0,automation_keys:[],
      previous_automation_keys:["action","action/subkey"],defaults_cleared:true}},
    {method:"set_domain_control",effect:{action:"assist_detection",queue_confirmed:true,mission_completion_confirmed:false,
      native_order_id:17,queue_mode:"replace",effective_target_id:0}},
    {method:"set_domain_control",effect:{action:"confirm_calling_completion",relation_id:0,completion_key_id:5,completion_id:0,
      previous_pending_completions:1,pending_completions:0,completion_acknowledged:true}},
    {method:"set_domain_control",effect:{action:"reject_calling",relation_id:0,calling_key:"mod_calling",
      next_calling_key:"mod_new",pending_completions:0,calling_rejected:true}},
    {method:"set_domain_control",effect:{action:"send_gravity_snare",queue_confirmed:true,mission_completion_confirmed:false,
      native_order_id:23,queue_mode:"append",effective_target_id:9,snare_design_id:0,system_id:0}},
    {method:"order_fleet_move",effect:{action:"cancel",cancelled_task:"sustain_cosmic_storm",order_token:0x43ec,
      cancelled_native_order_id:24,cancelled_active_order:true,other_orders_preserved:true,effective_target_id:4,storm_id:0}},
    {method:"order_fleet_move",effect:{action:"cancel",cancelled_task:"assist_detection",order_token:0x3334,
      cancelled_native_order_id:17,cancelled_active_order:false,other_orders_preserved:true,effective_target_id:0}},
    {method:"order_survey",action:"auto_survey",automation_options:["explore","anomalies"],automation_enabled:true},
    {method:"set_domain_control",effect:{action:preference.action,area:"physics",enabled:false,previous_enabled:true,other_areas_preserved:true}}
  ];
  for(const op of evidence){
    const result=briefRead("get_control_state",{status:"ok",data:{operations:[op]}});
    for(const [k,v] of Object.entries(op))assert.deepEqual(result.data.operations[0][k],v,k);
  }
});
test("U1.settingsRoutes both registries dispatch narrow settings and preserve the original ID across SP and paired grants",async t=>{
  for(const mode of ["compact","full"])for(const paired of [false,true]){
    const dir=paired?await mkdtemp(join(tmpdir(),"sap-u1-pair-")):undefined;
    if(dir)t.after(()=>rm(dir,{recursive:true,force:true,maxRetries:5}));
    const who=paired?participant:scope;
    await checks(mode,async({call,state})=>{
      state.fixtures=settingPages();
      state.settings=true;
      if(!paired){
        const observed=await call("ai_player_observe_empire",{session_id:scope.session_id,country_id:0});
        assert.equal(observed.status,"ok");
        const early=await call("ai_player_set_domain_control",{...who,...preference,operation_id:"unheld"});
        assert.notEqual(early.status,"ok");
        assert.equal(state.writes.some(w=>w.id==="unheld"),false);
        const held=await call("ai_player_set_empire_control_mode",{...who,mode:"full_control",scope:"full_strategy",
          country_id:0,operation_id:"hold-settings",confirm:true});
        assert.equal(held.status,"ok",JSON.stringify(held).slice(0,380));
      }
      const cards=await settingCards(call,who);
      for(const [index,expected] of [home,restriction,preference].entries()){
        const method=index===0?"order_military_action":"set_domain_control";
        const card=cards[index],id="setting-"+index;
        assert.deepEqual(card?.params,expected,mode+"/"+paired+"/"+expected.action);
        assert.deepEqual(new Set(card.missing),new Set(paired?["operation_id","confirm"]:["operation_id"]));
        const request={...who,...(card.op?{op:card.op}:{}),...card.params,operation_id:id,...(paired?{confirm:true}:{})};
        if(paired){
          const prev=state.pair.actions[method];
          state.pair.actions[method]={...prev,granted_actions:prev.granted_actions.filter(a=>a!==expected.action)};
          assert.equal((await settingCards(call,who))[index],undefined);
          const denied=await call(card.tool,request);
          assert.equal(denied.data.submitted,false,JSON.stringify(denied).slice(0,400));
          assert.equal(state.ledger.has(id),false);
          state.pair.actions[method]=prev;
        }
        const result=await call(card.tool,request);
        assert.equal(result.status,"ok",JSON.stringify(result).slice(0,560));
        assert.equal(result.data.operation_id,id);
        assert.equal(result.data.follow_up.inspect[0].method,["get_fleets","get_star_systems","get_research"][index]);
        const sent=state.writes.find(w=>w.id===id);
        assert.equal(sent.method,method);
        assert.deepEqual(sent.params,{...expected,...(paired?{p0:true,country_id:0,confirm:true,
          expected_world_id:"u1-world",expected_control_version:5}:{})});
        const lookup=await call(mode==="full"?"ai_player_get_control_state":"ai_player_control",
          {...who,...(mode==="full"?{}:{op:"state"}),operation_id:id});
        const original=paired?lookup.data.operation:lookup.data.operations[0];
        assert.equal(original.operation_id,id);
        assert.equal(original.operation_phase,"submitted");
        if(paired){
          const replay=await call(card.tool,request);
          assert.equal(replay.data.readback_only,true);
          assert.equal(replay.data.operation_id,id);
        }
        assert.equal(state.writes.filter(w=>w.id===id).length,1);
      }
      assert.ok(state.ledger.size===3);
      const systems=scienceRows(),ack={action:"confirm_calling_completion",relation_id:0,completion_key_id:5,completion_id:0,commit:true};
      state.fixtures.get_star_systems={offset:0,window_id:"science",systems};
      state.fixtures.get_government=patronChoices();
      if(paired){
        state.pair.granted_methods.push("append_fleet_orders");
        state.pair.actions.set_domain_control.granted_actions.push(...tasks,ack.action);
      }
      const science=await settingPage(call,who,"get_star_systems",scienceQuery);
      let patron=(await settingPage(call,who,"get_government",{civic_targets:true})).rows[0];
      const reject={action:"reject_calling",relation_id:0,calling_key:"mod_calling",commit:true};
      if(paired){
        for(const row of science.rows)assert.deepEqual(write(row).map(c=>c.params.queue_mode),["append"]);
        assert.equal(settingCard(patron,"reject_calling"),undefined);
        state.pair.actions.set_domain_control.granted_actions.push(reject.action);
        patron=(await settingPage(call,who,"get_government",{civic_targets:true})).rows[0];
      }
      for(const [index,expected] of [...systems.map(s=>({...s.arguments,queue_mode:"append"})),ack,reject].entries()){
        const card=settingCard(science.rows[index]??patron,expected.action);
        assert.deepEqual(card?.params,expected);
        const id="dlc-"+index;
        const request={...who,...(card.op?{op:card.op}:{}),...card.params,operation_id:id,...(paired?{confirm:true}:{})};
        const result=await call(card.tool,request);
        assert.equal(result.status,"ok",JSON.stringify(result).slice(0,450));
        assert.equal(result.data.operation_id,id);
        if(paired)assert.equal((await call(card.tool,request)).data.readback_only,true);
        const sent=state.writes.filter(w=>w.id===id);
        assert.equal(sent.length,1);
        assert.equal(sent[0].method,"set_domain_control");
        assert.deepEqual(sent[0].params,{...expected,...(paired?{p0:true,country_id:0,confirm:true,
          expected_world_id:"u1-world",expected_control_version:5}:{})});
      }
      if(paired){
        state.fixtures=settingPages();
        state.pair.connection_verified=false;
        assert.deepEqual(await settingCards(call,who),[undefined,undefined,undefined]);
      }
    },dir);
  }
});
test("U1.scope paired method, action, queue, voting, war and draft grants do not imply one another",()=>{
  const actor={session_id:"game",player_id:"p0-game",country_id:0,p0:true,confirm:true,operation_id:"u1"};
  const choice={...actor,area:"physics",tech_key:"tech_current"};
  assert.equal(p0Invalid("set_research",choice),undefined);
  assert.equal(p0Invalid("set_research",{...choice,player_id:"human"}),"p0_scope_required");
  assert.equal(p0Invalid("set_research",{...choice,confirm:false}),"p0_explicit_confirmation_and_id_required");
  assert.equal(p0Invalid("set_research",{...choice,action:"cancel",expected_current_tech_key:choice.tech_key}),
    "exact_ordinary_research_cancellation_required");
  assert.equal(p0Invalid("queue_construction",{...actor,construction_type:"building",queue_another:true}),
    "additional_copy_requires_sp_district_or_new_building_and_operation_id");
  for(const [method,params,grant] of [
    ["order_survey",{append_queue:true},"append_fleet_orders"],
    ["order_survey",{action:"research_anomaly"},"research_anomaly"],
    ["order_fleet_move",{replace_current:true},"replace_fleet_orders"],
    ["set_domain_control",{action:"lock_bypass",queue_mode:"append"},"append_fleet_orders"],
    ["set_domain_control",{action:"active_reconnaissance",queue_mode:"replace"},"replace_fleet_orders"],
    ["set_domain_control",{action:"assist_detection",queue_mode:"append"},"append_fleet_orders"],
    ["set_domain_control",{action:"terraform_fleet",queue_mode:"replace"},"replace_fleet_orders"],
    ["set_domain_control",{action:"explore_astral_rift",queue_mode:"append"},"append_fleet_orders"],
    ["set_domain_control",{action:"initiate_cosmic_storm",queue_mode:"replace"},"replace_fleet_orders"],
    ["set_domain_control",{action:"sustain_cosmic_storm",queue_mode:"append"},"append_fleet_orders"],
    ["set_domain_control",{action:"send_gravity_snare",queue_mode:"replace"},"replace_fleet_orders"],
    ["queue_construction",{construction_type:"zone"},"zone"],
    ["set_domain_control",{action:"cast_vote"},"cast_vote"],
    ["respond_diplomatic_offer",{war_invitation:true},"war_invitation"],
    ["build_military_ship",{ship_role:"constructor"},"build_civilian_ship"]
  ]){
    assert.ok(businessGrantIssue(method,params,[method]));
    assert.ok(businessGrantIssue(method,params,[grant]));
    assert.equal(businessGrantIssue(method,params,[method,grant]),undefined);
  }
  const take={...actor,scope:"full_strategy",mode:"manual_hold",planet_id:"all",confirmed_roster:{a:1,b:2,c:0}};
  assert.equal(p0Invalid("set_construction_mode",{...take,granted_methods:["respond_diplomatic_offer","war_invitation"]}),undefined);
  assert.equal(p0Invalid("set_construction_mode",{...take,granted_methods:["war_invitation"]}),"invalid_business_grant");
  const granted_methods=["set_domain_control","append_fleet_orders"];
  assert.equal(p0Invalid("set_construction_mode",{...take,granted_methods}),undefined);
  assert.equal(p0Invalid("set_construction_mode",{...take,granted_methods:["append_fleet_orders"]}),"invalid_business_grant");
  assert.equal(businessGrantIssue("set_domain_control",{action:"lock_bypass",queue_mode:"replace"},granted_methods),
    "fleet_queue_mode_not_granted");
  for(const [method,params,variant] of [
    ["propose_diplomatic_action",{action:"action_negotiate_existing_agreement"},"agreement_draft"],
    ["propose_diplomatic_action",{action:"action_invite_to_federation"},"federation_invite"],
    ["propose_diplomatic_action",{action:"action_vote_for_federation_law"},"federation_law"],
    ["propose_diplomatic_action",{action:"action_offer_trade_deal"},"trade_draft"],
    ["propose_diplomatic_action",{action:"set_defender_war_goal"},"defender_war_goal"],
    ["respond_diplomatic_offer",{federation_vote:true},"federation_vote"],
    ["respond_diplomatic_offer",{war_invitation:true},"war_invitation"],
    ["claim",{remove:true},"claim_remove"]
  ]){
    assert.equal(unsupportedVariant(method,params,{supported_variants:[variant]}),false);
    assert.equal(unsupportedVariant(method,params,{supported_variants:["diplomatic_proposal"]}),true);
  }
  assert.ok(unsupportedVariant("set_domain_control",{action:"market_trade",trade_side:"buy"},{supported_trade_sides:["sell"]}));
  assert.ok(unsupportedVariant("resolve_event",{spy_stage:"archive"},{spy_choices:false}));
  assert.ok(unsupportedVariant("resolve_event",{site_stage:"archive"},{site_choices:false}));
});
const readAudit=path=>JSON.parse(readFileSync(new URL("../../docs/"+path,import.meta.url),"utf8"));
test("U1.actionMatrix every published and additional descriptor resolves to real reads and typed selectors",async()=>{
  const {actions:map,profiles,registry}=readAudit("actions/ogas.json");
  const pin=/^https:\/\/github\.com\/V2t-Nostalgia\/OGAS\/blob\/[0-9a-f]{40}\//.exec(registry)?.[0];
  assert.ok(pin);
  assert.equal(map.length,238);
  assert.equal(new Set(map.map(x=>x.id)).size,238);
  const released=map.filter(x=>x.publishedLine);
  assert.equal(released.length,160);
  assert.equal(new Set(released.map(x=>x.publishedLine)).size,160);
  assert.deepEqual(new Set(map.map(x=>x.profile)),new Set(Object.keys(profiles)));
  for(const profile of Object.values(profiles)){
    for(const key of ["actor","candidates","price","verify","local","read"]) assert.ok(profile[key].length);
    for(const file of profile.local){
      assert.match(file,/^bridge\/(include|src)\/[a-zA-Z0-9_./]+$/);
      assert.ok(readFileSync(new URL("../../"+file,import.meta.url),"utf8").length>0);
    }
  }
  for(const mode of ["compact","full"])await checks(mode,async({call,client,state})=>{
    const exported=new Set((await client.listTools()).tools.map(x=>x.name));
    const seen=new Map();
    const route=async(method,action)=>{
      const key=method+"/"+action;
      if(!seen.has(key)){
        const reply=await call("ai_player_get_status",{discover:{method,action}});
        assert.equal(reply.status,"ok",key);
        const match=reply.data.routes.find(x=>x.method===method&&(!action||x.action===action));
        assert.ok(match,key);
        assert.ok(exported.has(match.tool),key);
        seen.set(key,match);
      }
      return seen.get(key);
    };
    for(const row of map){
      assert.ok(row.source.startsWith(pin)&&/#L[1-9][0-9]*$/.test(row.source));
      if(row.gap)assert.ok(row.gap.priority&&row.gap.scenarioAndImpact&&row.scope);
      const reads=profiles[row.profile].read;
      for(const name of reads)assert.equal((await route(name)).read_only,true,row.id);
      if(!row.routes){
        assert.ok(row.gap,row.id);
        assert.equal(row.sp,"no_write");
        assert.equal(row.mp,"no_write");
        continue;
      }
      assert.equal(row.sp,"authorized_ai");
      assert.equal(row.mp,"paired_grant");
      for(const {method,select,spFlags,mpFlags,extraGrant} of row.routes){
        const action=method==="set_domain_control"?select.action[0]:undefined;
        const detail=await route(method,action);
        assert.equal(detail.read_only,false,row.id);
        if(action){
          assert.ok(detail.reads.some(x=>reads.includes(x)),row.id+" lacks candidate lookup");
          assert.deepEqual(spFlags,["commit","confirm"].filter(key=>detail.singleplayer[key]));
          assert.deepEqual(mpFlags,["p0","commit","confirm"].filter(key=>detail.multiplayer[key]));
        }else{
          assert.deepEqual(mpFlags,["p0","confirm"]);
          assert.ok(detail.source_reads.some(x=>reads.includes(x.method)),row.id+" lacks a related view");
          for(const key of mpFlags)assert.ok(detail.parameters[key],row.id+"/"+key);
        }
        if(extraGrant){
          const args=Object.fromEntries(Object.entries(select).map(([k,v])=>[k,v[0]]));
          assert.ok(businessGrantIssue(method,args,[method]),row.id);
          assert.equal(businessGrantIssue(method,args,[method,extraGrant]),undefined);
        }
        for(const [field,options] of Object.entries(select)){
          if(action&&field==="action")continue;
          const spec=detail.parameters[field];
          assert.ok(spec,row.id+"/"+field);
          for(const value of options){
            if(spec.choices)assert.ok(spec.choices.includes(value),row.id+"/"+value);
            else if(spec.value!==undefined)assert.equal(spec.value,value);
            else assert.equal(spec.type,typeof value,row.id+"/"+field);
          }
        }
        if(select.action){
          assert.ok(unsupportedVariant(method,{action:select.action[0]},{granted_actions:[]}));
          assert.equal(unsupportedVariant(method,{action:select.action[0]},{granted_actions:select.action}),false);
        }
      }
    }
    assert.deepEqual(state.reads,[]);
    assert.deepEqual(state.writes,[]);
  });
});

test("U1.provenance pinned files, distinct release status, license boundaries and local links",()=>{
  const docs=readAudit("upstream/sources.json");
  const sha=/^[a-f0-9]{40}$/;
  assert.equal(new Set(docs.map(x=>x.repository)).size,12);
  for(const source of docs){
    assert.ok(source.refs.head&&source.reviewed.some(x=>x.role==="source"));
    const repo="https://github.com/"+source.repository;
    for(const [kind,ref] of Object.entries(source.refs)){
      assert.match(ref.commit,sha);
      assert.ok(Number.isFinite(Date.parse(ref.date)));
      if(kind==="stable")assert.ok(Number.isFinite(Date.parse(ref.published)));
      if(ref.license==="No repository license")assert.equal(ref.licenseSource,undefined);
      else{
        assert.equal(ref.licenseSource,repo+"/blob/"+ref.commit+"/LICENSE");
        assert.match(ref.licenseBlob,sha);
      }
      for(const item of source.reviewed){
        assert.ok(item.head?.url);
        const proof=item[kind];
        if(!proof||proof==="same blob and license")continue;
        assert.equal(proof.url,repo+"/blob/"+ref.commit+"/"+item.path);
        assert.match(proof.blob,sha);
        assert.ok(proof.license);
      }
    }
    for(const patch of source.patches){
      assert.match(patch.commit,sha);
      assert.ok(Number.isFinite(Date.parse(patch.date)));
      if(patch.license)assert.match(patch.licenseBlob,sha);
      assert.ok(patch.paths.length);
    }
  }
  const byName=prefix=>docs.find(x=>x.repository.startsWith(prefix+"/"));
  const ogas=byName("V2t-Nostalgia");
  assert.equal(ogas.refs.head.license,"GPL-3.0-only");
  assert.equal(ogas.reviewed.find(x=>x.path==="docs/releases/v0.6.0.md").head.license,"CC-BY-SA-4.0");
  for(const item of readAudit("actions/ogas.json").actions){
    const source=item.source.split("#")[0];
    assert.ok(ogas.reviewed.some(x=>x.head.url===source),item.id);
  }
  assert.equal(byName("3v4d3").refs.stable.license,"No repository license");
  assert.equal(byName("3v4d3").refs.head.license,"MIT");
  assert.match(byName("Metayyt").refs.head.license,/Addendum/);
  for(const dir of ["upstream","actions"]){
    const path=new URL("../../docs/"+dir+"/README.md",import.meta.url);
    const doc=readFileSync(path,"utf8");
    for(const [,link] of doc.matchAll(/\]\(([^)]+)\)/g)){
      if(link.startsWith("https://"))continue;
      const target=new URL(link,path);
      assert.ok(target.href.startsWith(new URL("../../",path).href),link);
      assert.ok(readFileSync(target,"utf8").trim(),link);
    }
  }
});

// Exercise the installed layout, real journal and local save staging. Only
// the pipe is simulated. No user campaign, launcher or host log is accessed.
test("U1.hostStart waits for the actual world and verifies the linked intro receipt",async t=>{
  const {copyFile,mkdir,mkdtemp,rm,writeFile}=await import("node:fs/promises");
  const {tmpdir}=await import("node:os"),{join}=await import("node:path");
  const {pathToFileURL}=await import("node:url"),{randomUUID}=await import("node:crypto");
  const dir=await mkdtemp(join(tmpdir(),"sap-host-opening-"));
  t.after(()=>rm(dir,{recursive:true,force:true,maxRetries:3}));
  for(const name of ["Host-Session.mjs","Host-Presets.mjs","Host-Design.mjs","Host-Journal.mjs"])
    await copyFile(new URL("../../m56/unified/"+name,import.meta.url),join(dir,name));
  const dist=join(dir,"mcp-server","dist");
  await mkdir(dist,{recursive:true});
  await writeFile(join(dir,"package.json"),'{"type":"module"}');
  for(const name of ["config.js","protocol.js","pipe-client.js"])
    await writeFile(join(dist,name),"export * from "+JSON.stringify(new URL("../dist/"+name,import.meta.url).href));
  const {runHost}=await import(pathToFileURL(join(dir,"Host-Session.mjs")).href);
  const menu={screen:"main_menu",host_scope:"host-menu-test",host_process:"10.20",local_menu_controls:true,
    save_root:join(dir,"saves"),isolated_campaign:"stellaris-ai-player-isolated"};
  await mkdir(join(menu.save_root,"fixture"),{recursive:true});
  // A ZIP containing only an original, synthetic meta entry.
  await writeFile(join(menu.save_root,"fixture","test.sav"),Buffer.from(
    "UEsDBBQAAAAAAPB6ml0Q9YbFLgAAAC4AAAAEAAAAbWV0YW5hbWU9InRlc3QiCmRhdGU9IjIyMDEuMDEuMDEiCnZlcnNpb249IjQuNi4yIgpQSwECFAAUAAAAAADweppdEPWGxS4AAAAuAAAABAAAAAAAAAAAAAAAgAEAAAAAbWV0YVBLBQYAAAAAAQABADIAAABQAAAAAAA=","base64"));
  async function scenario(mode){
    const id=randomUUID(),world="sp-test-3",writes=[];
    const load=mode==="load",preset=mode==="preset"||mode==="pausedPreset",advanced=mode==="advanced";
    const paused=mode.startsWith("paused"),noIntro=advanced||paused;
    const beforeClose=["before","pausedTransient","pausedCapital","pausedPopup","pausedCampaign"].includes(mode);
    const args=load?["load","fixture","test",id]:preset?["start_preset","test","prescripted",id]:["start_random",id];
    const launch={action:args[0],operation_id:id,host_process:menu.host_process,submitted_scope:menu.host_scope,
      expected_screen:"in_game",status:"pending",submitted:true,completion_confirmed:false};
    const frame=(session,visible,operation)=>({status:"ok",data:{host_process:menu.host_process,screen:"in_game",
      game_date:"2200.01.01",host_scope:session,local_session_id:session,local_session_controls:true,
      ...(paused?{is_paused:true,clock_locked:false,paused_by_popup:mode==="pausedPopup",pause_reason:"manual_or_native",
        host_window_count:0,save_campaign:"fixture_1401",save_campaign_source:
          mode==="pausedCampaign"?"native_existing_directory":"native_generated_directory"}:{}),
      clock_readable:true,host_windows_readable:true,start_screen_shown:visible,
      host_window_kind:visible?"start_screen":null,operation,operation_matches:true}});
    let step=0,last;
    const pipe={async request(method,{parameters:p,sessionId,operationId}){
      if(method==="get_host_state"){
        if(!step)return {status:"ok",data:{...menu,operation:null}};
        if(last)return last;
        const transient=step++===1&&["normal","paused","pausedPreset","lateIntro"].includes(mode);
        if(transient)return frame("sp-test-1",false,launch);
        const receipt={...launch,screen:"in_game",resulting_scope:world,local_session_id:world};
        if(load||mode==="early")return frame(world,false,{...receipt,completion_confirmed:true,status:"ok",
          ...(load?{isolated_save_destination:true,start_screen:"not_shown",completion_basis:"isolated_save_loaded"}:{})});
        return frame(mode==="before"?"sp-test-4":world,!noIntro,{...receipt,awaiting_start_screen_close:true,
          start_screen:noIntro?"not_shown":"shown",completion_basis:paused?"paused_world_initialized":
            advanced?"simulation_advanced":"start_screen_observed",
          ...(paused?{opening_date:"2200.01.01",local_capital_verified:mode!=="pausedCapital",
            stable_samples:mode==="pausedTransient"?1:3,stable_ms:mode==="pausedTransient"?0:2000}:{}),
          ...(preset?{preset_handoff_confirmed:true}:{})});
      }
      assert.equal(method,"host_control");
      writes.push([p.action,sessionId,operationId,p.opening_operation_id]);
      if(!step){
        step=1;
        if(load)Object.assign(launch,{file:p.file,campaign:menu.isolated_campaign});
        return {status:"pending",data:launch};
      }
      if(mode==="failed")return {status:"not_bound",data:{submitted:false}};
      last=frame(mode==="after"?"sp-test-4":world,mode==="visible",{...launch,status:"ok",
        screen:"in_game",resulting_scope:world,local_session_id:world,completion_confirmed:true,
        intro_operation_id:id+"-intro",start_screen:noIntro?"not_shown":"closed",
        ...(paused?{opening_date:"2200.01.01",local_capital_verified:true,stable_samples:3,stable_ms:2000,
          completion_basis:"paused_world_initialized"}:{}),
        ...(preset?{preset_handoff_confirmed:true}:{})});
      if(mode==="pausedClockChanged")last.data.game_date="2200.01.02";
      return {status:"ok",data:{operation_id:id+"-intro",action:"close_start_screen",submitted_scope:world,
        host_process:menu.host_process,submitted:!noIntro||mode==="pausedUnexpectedClose",completion_confirmed:true,start_screen_shown:false,
        quick_start_cleared:mode!=="uncleared"}};
    }};
    const options={signal:AbortSignal.timeout(12000)};
    const result=await runHost(pipe,args,options);
    const ok=["normal","preset","advanced","load","paused","pausedPreset","lateIntro"].includes(mode);
    assert.equal(result.status,ok?"ok":"outcome_unknown",mode);
    assert.equal(result.data.completion_confirmed,ok,mode);
    if(ok)assert.equal(result.data.start_screen,noIntro||load?"not_shown":"closed",mode);
    if(paused&&ok){
      assert.equal(result.data.opening_date,"2200.01.01");
      assert.equal(result.data.completion_basis,"paused_world_initialized");
    }
    if(mode==="normal"||mode==="paused"){
      const again=await runHost(pipe,args,options);
      assert.equal(again.data.original_lookup_only,true);
      assert.equal(again.data.start_screen,paused?"not_shown":"closed");
    }
    const expected=[[args[0],menu.host_scope,id,undefined]];
    if(!load&&!beforeClose&&mode!=="early")expected.push(["close_start_screen",world,id+"-intro",id]);
    assert.deepEqual(writes,expected,mode);
  }
  await Promise.all(["normal","preset","load","advanced","early","before","after","failed","visible","uncleared"].map(scenario));
  await Promise.all(["paused","pausedPreset","lateIntro","pausedTransient","pausedCapital","pausedPopup","pausedCampaign",
    "pausedClockChanged","pausedUnexpectedClose"].map(scenario));
});
