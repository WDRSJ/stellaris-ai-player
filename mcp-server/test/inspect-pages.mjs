import {test} from "node:test";
import assert from "node:assert/strict";
import { Client } from "@modelcontextprotocol/sdk/client/index.js";
import { InMemoryTransport } from "@modelcontextprotocol/sdk/inMemory.js";
import { McpServer } from "@modelcontextprotocol/sdk/server/mcp.js";
import { registerTools } from "../dist/tools.js";
import { LiteRuntime } from "../dist/lite.js";

test("retain every detail of the original observation across pages", async () => {
const lite=new LiteRuntime({toolMode:"full"});

const session = {session_id: "sp-inspect", player_id: "observer-sp-inspect"};
const sample = {
  system_id: 249,
  name: "Sol",
  survey_check: {fleet_id: 0, native_valid: true, native_append_valid: true},
  native_route: {reachable: true, estimated_days_raw: 0, systems: Array.from({length: 600}, (_, i) => i)},
  anomalies: Array.from({length: 90}, (_, i) => ({planet_id: i, native_tooltip: `Telemetry ${i}: ${"α".repeat(100)}`})),
  notes: "科学🛰️".repeat(1200)
};
let generation = "1";
let exactReads = 0;
let statusReads = 0;
const server = new McpServer({name: "inspect-paging-fixture", version: "1"});
registerTools(server, {
  async request(method, args) {
    assert.notEqual(args.changesState, true);
    let data = {};
    if (method === "get_star_systems") {
      if (args.parameters.system_id === 249) {
        exactReads++;
        data = {systems: [sample], offset: 0, next_offset: null, total_count: 1};
      } else {
        data = {systems: [{system_id: 0, name: "Baseline"}], offset: 0, next_offset: null, total_count: 1};
      }
    } else if (method === "get_diplomacy") {
      assert.equal(args.parameters.diplomatic_view,"war_invitations");
      data = {section:"war_invitations",rows:[{war_invitation:true,actor_id:0,voter_id:2,recipient_id:9,
        proposal_id:"18014398509481984",can_vote:true,recorded_vote:null,invited_attacker_ids:[2,8]}]};
    } else if (method === "get_diplomatic_offers") {
      data = {offers:[{actor_id:3,proposal_id:"3",can_accept:false,can_reject:true,
        native_effects:"recipient terms",effects_perspective:"recipient",terms_page:[{amount:0}],next_terms_page:{terms_offset:2}}]};
    } else if (method === "get_ship_design_options") {
      data = {options:[{hull_key:"modded",stage_sources:[{base_design_id:0}],designer_selectable:true,
        country_can_build:false,buildability_scope:"shipyard"}]};
    } else if (method === "get_wars") {
      data = {wars:[{war_id:0, our_side:"attacker", attackers:[0,4], defenders:[7],
        participant_scope:"self_and_established_communications", attacker_war_exhaustion_raw:0,
        attacker_war_goal:{key:"wg_subjugation"}, defender_war_goal:null}]};
    } else if (method === "get_event_details") {
      data = {event_instance_id:7, event_token:"12", title:"Event", description:"Briefing", dialog_response:"Reply",
        selection_available:true, requires_resolution:true, dialog_count:2, terminal_choice_count:1,
        previous_dialog_option:0, completed_dialog_options:[0], options:[
          {option_index:1, selection_kind:"dialog_only", closes_event:false, allowed:true, native_tooltip:"Learn more"},
          {option_index:2, selection_kind:"resolve", closes_event:true, allowed:true}]};
    } else if (method === "get_fleets") {
      data = {fleets: [{fleet_id: 0, role: "science"}], offset: 0, next_offset: null, total_count: 1};
    } else {
      assert.equal(method, "get_status");
      statusReads++;
    }
    return {protocol_version: 1, request_id: "inspect", ...session, country_id: 0, game_date: "2201.01.01",
      revision: 5, status: "ok", data: {...data, build_id: "fixture", session_generation: generation}};
  }
}, {toolMode: "compact", logEnabled: false},lite);

function restore(pieces) {
  const page = {};
  for (const {path, value, offset, items, text} of pieces) {
    let dest = page;
    for (let i = 0; i < path.length - 1; i++) {
      const field = path[i];
      dest[field] ??= typeof path[i + 1] === "number" ? [] : {};
      dest = dest[field];
    }
    const field = path.at(-1);
    if (Array.isArray(items)) {
      dest[field] ??= [];
      items.forEach((item, i) => {dest[field][offset + i] = item;});
    } else if (typeof text === "string") {
      assert.equal((dest[field] ?? "").length, offset);
      dest[field] = (dest[field] ?? "") + text;
    } else dest[field] = value;
  }
  return page;
}

const client = new Client({name: "inspect-paging-client", version: "1"});
const [front, back] = InMemoryTransport.createLinkedPair();
await Promise.all([server.connect(back), client.connect(front)]);
const call = async args => (await client.callTool({name: "ai_player_get_status", arguments: args})).structuredContent;
const detailQuery = {method: "get_star_systems", params: {system_id: 249, detail: true, science_fleet_id: 0}, menu: true};
try {
  const extra = await call({...session,inspect:[
    {method:"get_diplomacy",params:{diplomatic_view:"war_invitations"},menu:"compact"},
    {method:"get_diplomatic_offers",menu:"compact"},
    {method:"get_ship_design_options",params:{category:"hulls"},menu:"compact"}]});
  const [votes,offers,designs]=extra.data.replies;
  assert.equal(votes.rows[0].recorded_vote,null);
  assert.deepEqual(votes.rows[0].menu.filter(c=>c.params.war_invitation).map(c=>c.params.accept),[true,false]);
  assert.equal(offers.rows[0].native_effects,"recipient terms");
  assert.equal(offers.rows[0].next_terms_page.terms_offset,2);
  assert.equal(offers.rows[0].terms_page[0].amount,0);
  assert.equal(designs.rows[0].country_can_build,false);
  assert.equal(designs.rows[0].stage_sources[0].base_design_id,0);
  const current = await call({...session, inspect:[
    {method:"get_wars",menu:"compact"},
    {method:"get_event_details",params:{event_instance_id:7,event_token:"12"},menu:"compact"}]});
  const [wars, conversation] = current.data.replies;
  assert.deepEqual(wars.rows[0].attackers,[0,4]);
  assert.deepEqual(wars.rows[0].defenders,[7]);
  assert.equal(wars.rows[0].participant_scope,"self_and_established_communications");
  assert.equal(wars.rows[0].attacker_war_exhaustion_raw,0);
  assert.equal(wars.rows[0].attacker_war_goal.key,"wg_subjugation");
  assert.equal(wars.rows[0].defender_war_goal,null);
  assert.equal(conversation.dialog_response,"Reply");
  assert.deepEqual(conversation.completed_dialog_options,[0]);
  assert.equal(conversation.terminal_choice_count,1);
  assert.equal(conversation.rows[0].selection_kind,"dialog_only");
  assert.equal(conversation.rows[0].native_tooltip,"Learn more");
  assert.equal(conversation.rows[1].closes_event,true);
  assert.ok(conversation.rows[0].menu.some(c=>c.params.event_token==="12"&&c.params.option_index===1));
  const routeRequests = [{method: "space", op: "systems"}, {method: "ai_player_get_star_systems"}, {method: "get_star_systems", op: "systems"}];
  const routes = await Promise.all(routeRequests.map(async discover => (await call({discover})).data.routes[0]));
  assert.deepEqual(routes[0], routes[1]);
  assert.deepEqual(routes[1], routes[2]);
  assert.equal(routes[0].tool, "ai_player_space");
  const conflict = await call({discover: {method: "get_star_systems", op: "outpost"}});
  assert.equal(conflict.data.reason, "unknown_operation");
  assert.deepEqual(conflict.data.choices.find(x => x.op === "systems"), {method: "space", op: "systems"});

  let reply = await call({...session, view:"records", inspect: [{method: "get_star_systems"}, {...detailQuery, track: true}, {method: "fleet", op: "list", params: {role: "science"}}]});
  assert.equal(reply.status, "ok", JSON.stringify(reply.data).slice(0,700));
  assert.equal(reply.game_date, "2201.01.01");
  assert.equal(reply.data.session_generation, generation);
  assert.equal(reply.data.build_id, "fixture");
  assert.equal(reply.data.replies[0].rows[0].system_id, 0);
  const summary = reply.data.replies[1];
  assert.equal(summary.rows[0].system_id, 249);
  assert.equal(summary.rows[0].survey_check.native_valid, true);
  assert.equal(summary.rows[0].native_route.estimated_days_raw, 0);
  assert.ok(summary.rows[0].menu.some(x => x.tool === "ai_player_navigate" && x.op === "survey" && x.params.fleet_id === 0));
  assert.equal(summary.view_token, undefined);
  const firstToken = reply.data.next_inspect;
  assert.equal(firstToken.view,"records");
  const wrong = await call({...firstToken, player_id: "observer-sp-other"});
  assert.equal(wrong.data.reason, "inspect_snapshot_unavailable_restart");

  const fragments = [...summary.fragments];
  const pageBytes = [Buffer.byteLength(JSON.stringify(reply))];
  let viewToken;
  let count = 0;
  while (reply.data.next_inspect && count++ < 30) {
    const input = reply.data.next_inspect;
    reply = await call(input);
    if (count === 1) {
      const replay = await call({inspect_token:input.inspect_token});
      assert.deepEqual(reply.data.replies, replay.data.replies);
    }
    assert.equal(reply.status, "ok");
    pageBytes.push(Buffer.byteLength(JSON.stringify(reply)));
    const item = reply.data.replies[0];
    if (item.fragmented) {
      assert.equal(item.fragment_offset, fragments.length);
      assert.ok(item.fragments.length > 0);
      fragments.push(...item.fragments);
      if (item.detail_complete) {
        viewToken = item.view_token;
        assert.equal(item.next_page, null);
      } else assert.equal(item.view_token, undefined);
    } else {
      assert.equal(item.method, "get_fleets");
      assert.equal(item.rows[0].fleet_id, 0);
    }
  }
  assert.equal(reply.data.next_index, null);
  assert.equal(exactReads, 1);
  assert.ok(viewToken);
  assert.ok(Math.max(...pageBytes) < 24 * 1024);
  const restored = restore(fragments).rows[0];
  const {menu, ...observed} = restored;
  assert.deepEqual(observed, sample);
  assert.ok(menu.length > 90);

  const unchanged = await call({...session, inspect: [{...detailQuery, since_view: viewToken}]});
  assert.deepEqual(unchanged.data.replies[0].changes, []);
  const difference = await call({...session, inspect: [{...detailQuery, since_view: viewToken, fields: ["name"]}]});
  assert.equal(difference.data.replies[0].view_reset, "scope_query_or_cache_changed");
  generation = "2";
  const reloaded = await call(firstToken);
  assert.equal(reloaded.data.reason, "inspect_scope_changed_restart");
  generation="1";
  lite.resetReadScope();
  const expired=await call(firstToken);
  assert.equal(expired.data.reason,"inspect_snapshot_unavailable_restart");
  const fresh=await call({...session,inspect:[{...detailQuery,since_view:viewToken}]});
  assert.equal(fresh.data.replies[0].view_reset,"scope_query_or_cache_changed");
  console.log(JSON.stringify({routes: routes.length, originalDetailBytes: Buffer.byteLength(JSON.stringify(sample)),
    pages: pageBytes.length, firstPageBytes: pageBytes[0], largestPageBytes: Math.max(...pageBytes), statusReads,
    menuActions: menu.length, nestedValuesPreserved: true}));
} finally {
  lite.close();
  await Promise.all([client.close(), server.close()]);
}
});
