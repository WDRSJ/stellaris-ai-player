// Exercise real MCP schemas and menu generation without a game or write pipe.
import {test} from "node:test";
import assert from "node:assert/strict";
import {Client} from "@modelcontextprotocol/sdk/client/index.js";
import {InMemoryTransport} from "@modelcontextprotocol/sdk/inMemory.js";
import {McpServer} from "@modelcontextprotocol/sdk/server/mcp.js";
import {registerTools} from "../dist/tools.js";
import {LiteRuntime} from "../dist/lite.js";
import {attentionTargets} from "../dist/attention-links.js";
import {playerMenu} from "../dist/player-menu.js";
import {draftError} from "../dist/p0-business.js";
import {businessGrantIssue} from "../dist/p0.js";

import {receiptFacts} from "../dist/brief-receipt.js";

test("compact original order retains votes separately from visible war participants",()=>{
  const facts={war_started:true,war_id:0,invited_attacker_ids:[0,4],joined_invited_ids:[0],
    invited_not_observed_ids:[4],all_invited_joined:false,invitation_ballot_id:"12000000000000001",
    invitation_vote_state:"passed",invitation_supported_ids:[0,4],invitation_rejected_ids:[]};
  const brief=receiptFacts({operations:[{operation_id:"joint",...facts}]},"joint");
  for(const [k,v] of Object.entries(facts))assert.deepEqual(brief[k],v,k);
});

test("ordinary war invitations need an exact quote and distinct third empires",()=>{
  const p={country_id:1,target_country_id:2,casus_belli:"mod_cb",war_goal:"mod_goal",invited_attacker_ids:[0,3]};
  for(const method of ["get_war_options","declare_war"]){
    assert.equal(draftError(method,p),undefined);
    for(const invited_attacker_ids of [[],[0,0],[0,1],[2],[0xffffffff]])
      assert.ok(draftError(method,{...p,invited_attacker_ids}));
  }
  for(const different of [{war_id:0},{proxy_war:true},{casus_belli:undefined},{offset:1}])
    assert.ok(draftError("get_war_options",{...p,...different}));
});

test("war, bombardment and planet weapon menus preserve native selections and queue grants",async()=>{
  const server=new McpServer({name:"war",version:"1"});
  const client=new Client({name:"war",version:"1"});
  const settings={toolMode:"full",logEnabled:false},lite=new LiteRuntime(settings);
  const schemas=new Map();
  try{
    registerTools(server,{request:()=>assert.fail("registry must not query a game")},settings,lite);
    const [a,b]=InMemoryTransport.createLinkedPair();
    await Promise.all([server.connect(a),client.connect(b)]);
    for(const {name,inputSchema:s} of (await client.listTools()).tools)
      schemas.set(name.replace(/^ai_player_/,""),Object.fromEntries(Object.keys(s.properties)
        .map(k=>[k,{isOptional:()=>!s.required?.includes(k)}])));
  }finally{lite.close();await Promise.all([server.close(),client.close()]);}
  const menu=(method,list,row,params,policy)=>playerMenu(method,list,row,params,tool=>({tool}),
    name=>schemas.get(name),!!policy,false,policy);
  const ballot={war_invitation:true,actor_id:0,proposal_id:"18014398509481984",can_vote:true,recorded_vote:null};
  const links=attentionTargets({...ballot,source:"war_invitations",type:"war_invitation"});
  assert.deepEqual(links.filter(t=>t.method.startsWith("get_diploma")),
    [{method:"get_diplomacy",params:{diplomatic_view:"war_invitations",proposal_id:ballot.proposal_id}}]);
  const vote=(row,variants)=>menu("get_diplomacy","rows",row,{diplomatic_view:"war_invitations"},
    {scope:"full_strategy",granted_methods:["respond_diplomatic_offer","war_invitation"],actions:{respond_diplomatic_offer:{supported_variants:variants}}})
    .filter(c=>c.tool==="respond_diplomatic_offer");
  assert.deepEqual(vote(ballot,["war_invitation"]).map(c=>c.params.accept),[true,false]);
  assert.equal(vote({...ballot,recorded_vote:false,can_vote:false},["war_invitation"]).length,0);
  assert.equal(vote(ballot,["diplomatic_reply","federation_vote"]).length,0);
  assert.ok(draftError("respond_diplomatic_offer",{war_invitation:true,federation_vote:true}));
  const lookup=menu("get_control_state","operations",{method:"order_military_action",action:"reinforce",
    operation_id:"ordered",fleet_id:7,factory_ship_ids:[0,3,0,null,4294967295]},{}).find(c=>c.params.ship_ids);
  assert.deepEqual(lookup.params.ship_ids,[0,3]);
  // One paid ship has already joined, but the native merge changed the
  // quota on a different (upgrade) design. Only offer a fresh read.
  const drift={method:"order_military_action",action:"reinforce",operation_id:"paid",fleet_id:0,template_id:0,
    paid_join_raised_satisfied_quota:true,paid_design_id:5,quota_change_design_id:8,quota_before_join:1,quota_after_join:2};
  const adjust=r=>menu("get_control_state","operations",r,{}).filter(x=>x.params.action==="template_remove_one");
  const [review]=adjust(drift);
  assert.ok(review.read_only);
  assert.equal(review.tool,"get_military_action");
  assert.deepEqual(review.params,{action:"template_remove_one",fleet_id:0,design_id:8,expected_desired:2,expected_template_id:0});
  assert.equal(adjust({...drift,paid_join_raised_satisfied_quota:false}).length,0);
  assert.equal(adjust({...drift,quota_after_join:4}).length,0);
  assert.equal(adjust({...drift,template_recovery_candidates:[{method:"order_military_action",desired_now:2,
    arguments:{...review.params,stage_index:0}}]}).length,1);
  const pair={target_country_id:7,casus_belli:"mod_cb",war_goal:"mod_wg"};
  const quote={...pair,invited_attacker_ids:[0,4]};
  const offers=p=>menu("get_war_options","checks",{...quote,native_valid:true,can_submit:true},p);
  assert.deepEqual(offers(quote).find(c=>c.tool==="declare_war")?.params,quote);
  assert.deepEqual(offers({...quote,invited_attacker_ids:[0]}),[]);
  const bombardment_options=[{bombardment_stance:"old",selected:true,available:true},
    {bombardment_stance:"blocked",available:false},{bombardment_stance:"mod_stance",available:true}];
  const choices=menu("get_fleets","fleets",{fleet_id:0,bombardment_options},{})
    .filter(c=>c.params.action==="set_bombardment_stance");
  assert.deepEqual(choices.map(c=>c.params.bombardment_stance),["mod_stance"]);
  const action="use_planet_killer",method="set_domain_control",target={action,fleet_id:0,planet_id:0};
  const row={...target,system_id:3,native_valid:true,queue_modes:["append","replace"],arguments:{...target,commit:true}};
  const p={purpose:"planet_killer_targets",system_id:3,fleet_id:0};
  const check=(override={},args=p,policy)=>menu("get_star_systems","systems",{...row,...override},args,policy);
  assert.deepEqual(check().map(c=>c.params.queue_mode),["append","replace"]);
  assert.deepEqual(check({native_valid:false}),[]);
  assert.deepEqual(check({planet_id:1}),[]);
  assert.deepEqual(check({},{...p,fleet_id:1}),[]);
  const granted_methods=[method,"append_fleet_orders"];
  const policy={scope:"full_strategy",granted_methods,actions:{[method]:{granted_actions:[action]}}};
  assert.deepEqual(check({},p,policy).map(c=>c.params.queue_mode),["append"]);
  assert.ok(businessGrantIssue(method,{...target,queue_mode:"replace"},granted_methods));
});
