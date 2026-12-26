import test from "node:test";
import assert from "node:assert/strict";
import { bounded, briefRead, decisionTables, decisionView, expandDecisionTables, frontMatter, READ_BUDGET } from "../dist/response-page.js";
import { receiptFacts } from "../dist/brief-receipt.js";
import { includeFields, includeSchema } from "../dist/brief-groups.js";
import { sharePairedRead } from "../dist/observation.js";
import { decisionRecords, readableJSON } from "../dist/decision-text.js";

test("share only identical paired grants delivered on this page, including country zero",()=>{
  const p0={country_id:0,control_version:3,business_ready:true,actions:{set_research:{experiment_eligible:true}}};
  const rows=[{index:3,status:"ok",data:{p0}}],data={p0:structuredClone(p0),current_tech_key:"t"};
  assert.deepEqual(sharePairedRead(data,rows),{p0_same_as_index:3,current_tech_key:"t"});
  assert.deepEqual(data.p0,p0);
  assert.equal(sharePairedRead(data,[{...rows[0],response_incomplete:true}]),data);
  data.p0.business_ready=false;
  assert.equal(sharePairedRead(data,rows),data);
});

test("text layouts keep escaped strings, large decimals and nested empty values",()=>{
  const s='界, ["x"]\n\\', field="nested".repeat(80);
  const data={id:"18446744073709551615",n:0,name:s.repeat(56),[field]:[],child:{[field]:{}}};
  assert.deepEqual(JSON.parse(readableJSON(JSON.stringify(data))),data);
  const records=decisionRecords(data).split("\n").map(v=>JSON.parse(v));
  assert.equal(records.every(([p])=>Array.isArray(p)),true);
  assert.equal(records.some(([,v])=>v.name===data.name),true);
  assert.equal(records.some(([p,v])=>p.at(-1)===field&&Array.isArray(v)&&!v.length),true);
  assert.equal(records.some(([p,v])=>p.at(-1)===field&&!Array.isArray(v)&&!Object.keys(v).length),true);
});

test("decision keeps 0, native eligibility, distinct localization, content and continuations", () => {
  const card = {key:"tech_mod", internal_key:"tech_mod", display_name:"A", localized_name:"B",
    description:"effect", localized_description:"effect", saved_raw:0, effective_cost_raw:"9007199254740993",
    availability:false, requirements:{native_queue_valid:false}, unavailable_reason:"busy",
    preference_arguments:{area:"society", tech_key:"tech_mod", replace_current:false}};
  const data = {country_id:0, event_cursor:0, next_page:{area:"society", offset:2},
    areas:{society:{point_scale:100000, current:null, candidates:[card]}},
    content:{items:[{kind:"tech", key:"tech_mod", effects:[{key:"new_mod_key", value:0}]}]}};
  const source = {status:"ok", country_id:0, data};
  const view = decisionView("get_research", source);
  const {internal_key, localized_description, ...expected} = card;
  assert.deepEqual(view.data.areas.society.candidates, [expected]);
  assert.equal(view.country_id, 0);
  assert.equal(view.data.event_cursor, 0);
  assert.deepEqual(view.data.next_page, data.next_page);
  assert.deepEqual(view.data.content, data.content);
  assert.equal(card.internal_key, "tech_mod");
  assert.equal(decisionView("new_method", source), source);
  assert.equal(decisionView("get_research", source, {view:"full"}), source);
  const gap = {...source, data:{...data, history_gap:true}};
  assert.equal(decisionView("get_research", gap), gap);
});

test("wire tables round trip sparse costs, native arguments and paired method directories", () => {
  const options = Array.from({length:8}, (_,i) => ({planet_id:0, construction_key:"mod_"+i, native_valid:i>1,
    effective_cost:{alloys:i}, cost_raw:{alloys:String(i*100000)}, cost_complete:true,
    ...(i===0 ? {reason:null} : i===1 ? {reason:"blocked"} : {})}));
  const actions = Object.fromEntries(options.map((x,i) =>
    ["method_"+i, {currently_available:x.native_valid, submission_supported:true, permission:"granted"}]));
  const data = {options, action_capabilities:actions, p0:{actions, country_id:0},
    next_page:{planet_id:0,offset:8}, next_wait:{watch:options}, arguments:{method:"mod", clauses:options}};
  const wire = decisionTables(data);
  assert.equal(wire.options.table, 1);
  assert.equal(wire.options.fields[0],"construction_key");
  assert.equal(wire.p0.actions.by, "capability");
  assert.deepEqual(wire.next_wait, data.next_wait);
  assert.deepEqual(wire.arguments, data.arguments);
  assert.deepEqual(expandDecisionTables(JSON.parse(JSON.stringify(wire))), data);
  assert.ok(JSON.stringify(wire).length < JSON.stringify(data).length);
});

test("reusing a table of paired cost objects preserves each column and the original lookup", () => {
  const cost = amount => ({resource_key:"mod_ore", raw_scale:100000, amount, native_valid:true});
  const quotes = Array.from({length:7}, (_,i) => ({native_effective_payment:cost(i*2), native_effective_refund:cost(i)}));
  const data = {quotes,site_selection_lookup:{clauses:quotes}};
  const wire = decisionTables(data);
  assert.equal(wire.quotes.table,1);
  assert.deepEqual(wire.site_selection_lookup,data.site_selection_lookup);
  const reused = decisionTables(JSON.parse(JSON.stringify(wire)));
  assert.deepEqual(reused,wire);
  assert.deepEqual(expandDecisionTables(reused),data);
  const repeated = {table:1,by:"capability",fields:["capability","ok"],rows:[["move",true],["move",false]]};
  assert.deepEqual(expandDecisionTables(repeated),repeated);
});

test("groups preserve the observed scope and make missing MOD keys explicit", () => {
  const source = {country_id:0, granted_methods:["set_research"], has_more:true, next_page:{offset:7},
    economy:{resources:[]}, military:{wars:0}, mod_balance:null, cost_raw:{energy:"0"}, reason:"busy",
    operations:[{operation_id:"original",submitted:false}]};
  const {military,...expected} = source;
  const include = includeSchema.parse(["economy","mod_balance","unknown_mod"]);
  const {projection,...selected} = includeFields("get_status",source,include);
  assert.deepEqual(selected,expected);
  assert.deepEqual(projection.unmatched,["unknown_mod"]);
  assert.equal(projection.omitted_count,1);
  const page = {section:"jobs",rows:[{job_id:0,actions:[]}],workforce_summary:{workforce:0}};
  assert.deepEqual(includeFields("get_planets",page,"jobs").rows,page.rows);
  assert.deepEqual(includeFields("get_planets",page,"zones").projection.unmatched,["zones"]);
  const market = {currency_key:"mod_gold",market_fee_by_side_percent:{buy:28},raw_scale:100000,monthly_trades:[]};
  const selection = includeFields("get_economy",market,"monthly_trades");
  assert.equal(selection.currency_key,market.currency_key);
  assert.deepEqual(selection.market_fee_by_side_percent,market.market_fee_by_side_percent);
  assert.equal(selection.raw_scale,market.raw_scale);
  assert.deepEqual(selection.monthly_trades,[]);
  const quotes = {...market,market_view:"all",rows:[{resource_key:"mod_ore",trade_side:"buy",native_valid:true}]};
  assert.equal(includeFields("get_economy",quotes,"market"),quotes);
  const breakdown = includeFields("get_economy",{rows:[{period:0}]},"market");
  assert.deepEqual(breakdown.projection.unmatched,["market"]);
  const sample = {status:"ok",revision:41,next_offset:14,values:{population:0}};
  const paired = includeFields("get_status",{atomic:false,samples:{get_economy:sample,get_wars:{status:"failed"}}},"economy");
  assert.deepEqual(paired.samples,{get_economy:sample});
  assert.equal(paired.atomic,false);
  assert.equal(paired.projection.omitted_sample_count,1);
});

test("domain pages retain the event target, deadline, quote and native continuation", () => {
  const event = {event_token:"evt",event_instance_id:0,subject_id:0,title:"Choice",description:"Effect",
    native_deadline_game_hour:0,requires_resolution:true,options:[{option_index:0,can_submit:false}],mod_context:{flag:false}};
  assert.equal(includeFields("get_event_details",event,"events"),event);
  assert.equal(includeFields("get_event_details",event,"options"),event);
  const alerts = {attention:[{event_token:"pending"}],sources:["native"],local_gui_read:false};
  assert.equal(includeFields("get_status",alerts,"summary"),alerts);
  assert.equal(includeFields("get_status",alerts,"events"),alerts);
  const slots = {options:[],requires_slot_filter:true,zone_slots:[{zone_slot_id:0}],slot_page:true};
  assert.equal(includeFields("get_planet_build_options",slots,"options"),slots);
  const queue = {section:"queue",rows:[],parallel_slots:2,queue_length:0};
  assert.equal(includeFields("get_planets",queue,"rows"),queue);
  const fleet = {fleets:[],fleet_revision:0,terminal_orders:[]};
  assert.equal(includeFields("get_fleets",fleet,"fleets").fleet_revision,0);
  const construction = {planets:[{planet_id:0,active_orders:[{operation_id:"a",queue_item_id:0}]}]};
  assert.equal(includeFields("get_construction_control_state",construction,"orders"),construction);
  const proposal = {action:"offer",target_country_id:0,cost:{influence:0},acceptance:null,
    can_submit:false,native_explanation:"requires contact",terms_page:{terms:[]},next_terms_page:{terms_offset:8}};
  assert.equal(includeFields("get_diplomatic_actions",proposal,"terms_page"),proposal);
});

test("paired receipts share one exact order but retain distinct evidence and follow-up calls", () => {
  const op = {operation_id:"archive",execution_stage:"dual_site_archive",site_archive_confirmed:true};
  const site_selection_next = {tool:"ai_player_resolve_event",arguments:{archive_operation_id:"archive",option_index:0}};
  const source = {status:"ok",data:{operation_id:"archive",operation:op,operations:[{...op}],site_selection_next}};
  const decision = decisionView("get_control_state",source);
  assert.equal(decision.data.operation,undefined);
  assert.deepEqual(decision.data.operations,[op]);
  assert.deepEqual(includeFields("get_control_state",decision.data,"operation").site_selection_next,site_selection_next);
  assert.deepEqual(receiptFacts(decision,"archive").site_selection_next,site_selection_next);
  source.data.operation = {...op,site_archive_confirmed:false};
  assert.equal(decisionView("get_control_state",source).data.operation.site_archive_confirmed,false);
  const cancel_stage = {status:"completed",tech_key:"old",execution_verified:true,saved_after_raw:"9007199254740993"};
  const selection_stage = {status:"rejected",execution_verified:false,reason:"busy"};
  const partial = {operation_id:"switch",partial_execution:true,failure_stage:"selection",cancel_stage,selection_stage};
  const {operation_id,...facts} = partial;
  assert.deepEqual(receiptFacts({status:"ok",data:{operations:[partial]}},operation_id),facts);
});

test("order facts distinguish execution, debit, refund and delivery and never borrow another ID", () => {
  const first = {operation_id:"a", operation_phase:"completed", delivery_confirmed:true};
  const op = {operation_id:"b", status:"queued", operation_phase:"pending", submitted:true,
    execution_verified:true, applied_turn:0, peer_applied_turn:0, queue_item_id:0,
    charge_confirmed:true, charge_raw:{alloys:"3300"}, refund_confirmed:false, delivery_confirmed:false};
  const source = {status:"ok", data:{operations:[first, {...op, last_readback:{...op, charge_raw:{alloys:"0"}}}]}};
  const view = decisionView("get_control_state", source);
  const readback = view.data.operations[1].last_readback;
  assert.ok(readback.same_as_order.includes("queue_item_id"));
  assert.deepEqual(readback.charge_raw, {alloys:"0"});
  const facts = receiptFacts(decisionTables(view), "b");
  const {status, operation_id, ...evidence} = op;
  assert.deepEqual(facts, {...evidence, operation_status:"queued", last_readback:{charge_raw:{alloys:"0"}}});
  const lookup = {status:"ok", data:{status:"ok",operation_id:"b",operation_phase:"pending",operation:op,operations:[op]}};
  const paired = receiptFacts(lookup,"b");
  assert.equal(paired.operation_status,"queued");
  assert.equal(paired.other_receipt_values,undefined);
  const noRow = {status:"ok",data:{status:"ok",operation_id:"b",operation_count:0,operations:[]}};
  assert.deepEqual(receiptFacts(noRow,"b"),{operation_in_reply:false});
  assert.deepEqual(receiptFacts(source, "missing"), {operation_in_reply:false});
  assert.deepEqual(receiptFacts({status:"invalid_request",data:{reason:"invalid_zone",submitted:false}}, "b"),
    {operation_in_reply:false, reason:"invalid_zone", submitted:false});
  const follow_up = {refresh:true,inspect:[{method:"get_planets",params:{colony_id:0,section:"zones"}}]};
  const denied = {reason:"invalid_zone",submitted:false,follow_up};
  assert.deepEqual(receiptFacts({data:denied},"b"),{operation_in_reply:false,...denied});
  assert.deepEqual(receiptFacts({data:{...denied,operation_id:"b"}},"b"),denied);
  assert.equal(receiptFacts({data:{...denied,operation_id:"c"}},"b").follow_up,undefined);
});

test("waiting with a large paired readback retains the whole watch and never acknowledges an omitted event", () => {
  const watch = {accepted:[{planet_id:0}], matches:[], unavailable:[]};
  const next_wait = {wait_token:"next", until_game_date:"2220.12.01", watch:watch.accepted};
  const brief = briefRead("get_control_state", {status:"ok", data:{watch,next_wait,goal_next:{wait_field:"next_wait"}}});
  assert.equal(brief.data.goal_next.wait_field, "next_wait");
  assert.deepEqual(brief.data.next_wait, next_wait);
  assert.deepEqual(brief.data.watch, watch);
  const clock = {is_paused:null,game_speed:0,clock_scope:"shared",game_clock_available:false};
  const data = {...clock,events:[{event:"construction_completed", seq:0}], watch, next_wait, level:"L0", mode:"multiplayer",
    operation:{method:"order_fleet_move",operation_id:"ongoing"}, extra:"x".repeat(READ_BUDGET)};
  const reply = frontMatter(bounded({status:"ok", data}));
  assert.deepEqual(reply.data.watch, watch);
  assert.deepEqual(reply.data.next_wait, next_wait);
  assert.deepEqual(reply.data.events, data.events);
  const over = bounded({status:"ok", data:{...data, events:[{text:data.extra}]}});
  assert.equal(over.status, "resync_required");
  assert.equal(over.data.next_wait, undefined);
  for (const [key,value] of Object.entries(clock)) {
    assert.equal(reply.data[key],value);
    assert.equal(over.data[key],value);
  }
  const observed = {is_paused:false,pause_source:null,at_war:false,read_status:"request_timeout",since_revision:0};
  const single = bounded({status:"ok",data:{...observed,events:[],watch,next_wait,extra:data.extra}});
  for (const [key,value] of Object.entries(observed)) assert.equal(single.data[key],value);
  assert.deepEqual(single.data.next_wait,next_wait);
});
