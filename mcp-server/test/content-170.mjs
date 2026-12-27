import test from "node:test";
import assert from "node:assert/strict";
import { mkdir, mkdtemp, rm, writeFile } from "node:fs/promises";
import { tmpdir } from "node:os";
import { dirname, join } from "node:path";
import { contentQuerySchema, makeContentEnricher } from "../dist/content-index.js";
import { attachContent, contentBudget } from "../dist/content-page.js";
import { READ_BUDGET } from "../dist/l2.js";

const reply=(data,session_id="sp-one")=>({status:"ok",country_id:0,player_id:"observer",session_id,data});
const research={areas:{physics:{candidates:[
  {key:"sample",localized_name:"In game",effective_cost:{research_points:130}},
  {key:"second"},{key:"undiscovered",visible:false}
]}}};

test("unknown and echoed keys never initiate file reads",async()=>{
  let calls=0;
  const enrich=makeContentEnricher(async()=>{calls++;throw new Error();});
  const info=await enrich("get_research",reply({...research,params:{tech_key:"echo"},
    selection_arguments:{tech_key:"echo"},next_page:{tech_key:"echo"}}),{keys:["echo","undiscovered"]});
  assert.equal(info.data.content.status,"not_visible_on_page");
  assert.deepEqual(info.data.content.not_visible_on_page,["echo","undiscovered"]);
  const rejected=await enrich("get_ship_design_options",reply({readback_complete:false,hull_key:"echo",options:[]}),{keys:["echo"]});
  assert.equal(rejected.data.content.status,"not_visible_on_page");
  assert.equal(contentQuerySchema.safeParse({path:"file"}).success,false);
  assert.equal(calls,0);
});

test("visible definitions follow mounts, load once, retain native facts and refresh after load",async t=>{
  const root=await mkdtemp(join(tmpdir(),"sap-content-"));
  t.after(()=>rm(root,{recursive:true,force:true}));
  async function put(path,value){
    const file=join(root,path);
    await mkdir(dirname(file),{recursive:true});
    await writeFile(file,value);
  }
  await put("user/settings.txt",'language="l_english"');
  await put("user/dlc_load.json",JSON.stringify({disabled_dlcs:[],enabled_mods:["mod/a.mod","mod/b.mod"]}));
  await put("user/mod/a.mod",'name="First" path="mod/a"');
  await put("user/mod/b.mod",'name="Final" path="mod/b" replace_path="common/traditions"');
  await put("game/common/traditions/old.txt","held = { modifier = { removed = 1 } }");
  await put("game/common/technology/base.txt","sample = { modifier = { attack = 1 } }");
  await put("user/mod/a/common/technology/base.txt","sample = { modifier = { attack = 2 } }");
  await put("user/mod/b/common/technology/base.txt",
    "sample = { inline_script = { script = bonus NUM = 3 } hidden_effect = { secret = 1 } }");
  await put("user/mod/b/common/inline_scripts/bonus.txt","modifier = { attack = $NUM$ }");
  await put("game/common/technology/other.txt",
    "second = { prerequisites = { sample undiscovered } modifier = { attack = @bonus } }");
  await put("game/common/scripted_variables/base.txt","@bonus = -0.25 @gain = 0.2");
  await put("game/common/starbase_modules/add.txt",
    "post = { construction_days = 120 station_modifier = { ship_speed_mult = @gain } }");
  await put("game/common/decisions/acts.txt",
    "action = { effect = { custom_tooltip = public_text hidden_effect = { custom_tooltip = hidden_text } "+
    "if = { limit = { has_owner = yes } custom_tooltip = hidden_text } } }");
  await put("game/localisation/english/actions_l_english.yml",
    'l_english:\n sm_post: "Outpost"\n public_text: "Gain $@gain|0%$ at [Root.GetName]"\n hidden_text: "Unseen text"\n');
  await put("game/common/buildings/sample.txt",
    "@value = 4 example = { planet_modifier = { housing = @[value*0.5] description = size_hint description_parameters = { N = @value } } "+
    "resources = { inline_script = { script = priced AMOUNT = @[value+value] } cost = { trigger = { hidden_condition = yes } secret = 5 } } }");
  await put("game/common/inline_scripts/priced.txt","cost = { minerals = $AMOUNT$ mult = 2 mult = value:actual }");
  await put("game/localisation/english/more_l_english.yml",
    'l_english:\n example: "Test"\n size_hint: "Spaces $N|0=+$"\n MOD_HOUSING: "Space provided"\n');
  await put("game/common/policies/rules.txt",
    "a = { option = { name = shared modifier = { score = 1 } } } b = { option = { name = shared modifier = { score = 2 } } }");
  await put("game/localisation/english/a_l_english.yml",'l_english:\n second:0 "Prior"\n');
  await put("user/mod/b/localisation/replace/english/extra_l_english.yml",
    'l_english:\n second:0 "Visible"\n sample_desc: "$second$ effect"\n');
  await put("game/common/special_projects/p.txt",'special_project = { key = "P_TEST" days_to_research = 90 }');
  await put("user/mod/b/common/situations/s.txt",[
    'mod_sit = { approach = { name = reply modifier = { speed = 1 } } approach = { name = unseen } }',
    'other = { approach = { name = reply modifier = { speed = 2 } } }'
  ].join("\n"));
  let opens=0;
  const enrich=makeContentEnricher(async()=>{opens++;return {game:join(root,"game"),user:join(root,"user")};});
  const events=await enrich("get_situations",reply({items:[
    {kind:"situation",key:"mod_sit",situation_id:0,approach_keys:["reply"]},
    {kind:"situation",key:"other",situation_id:11,approach_keys:["reply"]},
    {project_key:"P_TEST",project_id:8},{site_id:12,definition_key:"private",hidden:true}
  ],next_query:{project_key:"UNSEEN",project_id:9}}),{detail:"full"});
  const options=events.data.content.items;
  assert.deepEqual(options.filter(x=>x.kind==="approach").map(x=>x.effects[0].speed).sort(),[1,2]);
  assert.ok(options.some(x=>x.kind==="project"&&x.key==="P_TEST"&&!x.issue&&!!x.source));
  assert.ok(!options.some(x=>["unseen","private","UNSEEN"].includes(x.key)));
  const read=async(query,session)=>(await enrich("get_research",reply(research,session),query)).data.content;
  const [a,b]=await Promise.all([read({limit:1,detail:"full"}),read({search:"visible",related_to:"sample"})]);
  assert.equal(opens,1);
  assert.equal(a.next_offset,1);
  assert.equal(a.items[0].source,"mod:Final");
  assert.equal(a.items[0].name,"In game");
  assert.equal(a.items[0].description,"Visible effect");
  assert.equal(a.items[0].effects[0].attack,3);
  assert.deepEqual(b.items[0].links,{prerequisites:["sample"]});
  assert.equal(b.items[0].effects[0].attack,-0.25);
  assert.doesNotMatch(JSON.stringify([a,b]),/undiscovered|secret|base\.txt/u);
  assert.equal(research.areas.physics.candidates[0].effective_cost.research_points,130);
  assert.equal(research.content,undefined);
  const projected=await enrich("get_research",reply({...research,unrelated:"x".repeat(32000)}),
    {keys:["sample"]},undefined,reply({}));
  assert.equal(projected.data.content.items[0].name,"In game");
  const policies=await enrich("get_government",reply({policies:{groups:["a","b"].map(group_key=>
    ({group_key,options:[{key:"shared"}]}))}}),{keys:["shared"]});
  assert.deepEqual(policies.data.content.items.map(i=>[i.group_key,i.effects[0].score]),[["a",1],["b",2]]);
  const removed=await enrich("get_traditions",reply({items:[{kind:"tradition",key:"held"}]}));
  assert.equal(removed.data.content.items[0].issue,"definition_not_found");
  const choices=await enrich("get_traditions",reply({native_detail_requested:true,choices:[
    {tradition_key:"held",tree_key:"category",tree_name:"Heading",tree_description:"Rendered in country scope"}
  ]}),{detail:"full"});
  assert.equal(choices.data.content.native_detail,undefined);
  const tree=choices.data.content.items.find(row=>row.kind==="tree");
  assert.equal(tree.name,"Heading");
  assert.equal(tree.description,"Rendered in country scope");
  const site=reply({options:[{construction_key:"example",construction_type:"building",resource_cost:{minerals:39}}]});
  const findBuilding=async params=>(await enrich("get_planet_build_options",site,
    {search:"Space provided",search_in:"effects",...params})).data.content.items[0];
  const brief=await findBuilding({});
  assert.equal(brief.effect_names.housing,"Space provided");
  assert.equal(brief.scaled,undefined);
  const detail=await findBuilding({detail:"full"});
  assert.deepEqual(detail.scaled,[{scope:"cost",base:{minerals:8},factors:[2,"native"]}]);
  assert.equal(detail.effects[0].housing,2);
  assert.deepEqual(detail.tooltips,["Spaces +4"]);
  assert.doesNotMatch(JSON.stringify(detail),/secret|hidden_condition|value:actual/u);
  assert.equal(site.data.options[0].resource_cost.minerals,39);
  const actions=await enrich("get_planets",reply({section:"decisions",rows:[{decision_key:"action"}]}));
  assert.deepEqual(actions.data.content.items[0].effect_tooltips,{effect:["Gain 20% at [Root.GetName]"]});
  assert.ok(actions.data.content.items[0].limits.includes("dynamic_text"));
  assert.doesNotMatch(JSON.stringify(actions),/Unseen|hidden_text|has_owner/u);
  const designations=await enrich("get_planets",reply({section:"designations",rows:[{
    active_designation_key:"col_default",designation_key:"col_industry",arguments:{designation_key:"echo"}
  }]}));
  assert.deepEqual(designations.data.content.items.map(r=>r.key),["col_industry","col_default"]);
  const module={category:"module",starbase_id:0,slot_index:0,construction_key:"post",cost_raw:{alloys:200}};
  const stations=rows=>enrich("get_military_ship_build_options",reply({starbase_management:true,rows,
    next_query:{...module,construction_key:"other"}}),{detail:"full"},undefined,reply({}));
  const post=await stations([module]);
  assert.equal(post.data.content.matched,1);
  assert.equal(post.data.content.items[0].name,"Outpost");
  assert.deepEqual(post.data.content.items[0].native_cost_raw,{alloys:200});
  const different=(await stations([module,{...module,starbase_id:1,cost_raw:{alloys:500}}])).data.content.items[0];
  assert.equal(different.native_cost_raw,undefined);
  assert.ok(different.limits.includes("multiple_native_quotes"));
  assert.equal(post.data.content.items[0].base.construction_days,120);
  assert.deepEqual(post.data.content.items[0].effects,[{scope:"station_modifier",ship_speed_mult:0.2}]);
  await put("user/mod/b/common/technology/base.txt","sample = { modifier = { attack = 0 } }");
  assert.equal((await read({})).items[0].effects[0].attack,3);
  assert.equal((await read({},"sp-next")).items[0].effects[0].attack,0);
  assert.equal(opens,2);
});

test("native facts stay intact when the optional descriptions need several pages",()=>{
  const native=reply({proof:"x".repeat(15500),operation_id:"existing"});
  const items=Array.from({length:8},(_,i)=>({kind:"tradition",key:"test_"+i,description:"效果".repeat(400)}));
  const budget=contentBudget(native);
  const page=attachContent(native,{status:"ok",matched:8,items},{},budget);
  assert.equal(page.data.operation_id,"existing");
  assert.ok(Buffer.byteLength(JSON.stringify(page))<READ_BUDGET);
  assert.equal(page.data.content.next_offset,page.data.content.items.length);
  assert.ok(page.data.content.next_offset>0 && page.data.content.next_offset<8);
  const description="效果🌐".repeat(4096);
  let offset=0,text="";
  do{
    const result=attachContent(native,{status:"ok",matched:1,items:[{kind:"technology",key:"big",description}]},
      {fragment_offset:offset},budget);
    assert.ok(Buffer.byteLength(JSON.stringify(result))<READ_BUDGET);
    for(const f of result.data.content.fragments){assert.equal(f.offset,text.length);text+=f.text;}
    const next=result.data.content.next_fragment_offset;
    assert.ok(next===undefined || next>offset);
    offset=next;
  }while(offset!==undefined);
  assert.equal(text,description);
});
