import {test} from "node:test";
import assert from "node:assert/strict";
import { Client } from "@modelcontextprotocol/sdk/client/index.js";
import { InMemoryTransport } from "@modelcontextprotocol/sdk/inMemory.js";
import { McpServer } from "@modelcontextprotocol/sdk/server/mcp.js";
import { registerTools } from "../dist/tools.js";

test("preserve legacy aliases and single-writer preflight", async () => {
const server = new McpServer({ name: "bridge-fixture", version: "1" });
const calls = [];
let preflights = 0;
const receipt = { status: "construction_pending", order_id: 7, accepted_date: "2200.01.05",
  earliest_execution_date: "2200.01.06", planned_execution_track: "next_day", submitted_date: null };
registerTools(server, {
  async request(method, args) {
    if(method==="get_session") {
      assert.equal(args.changesState,false);
      preflights++;
      return {protocol_version:1,request_id:"s",session_id:"game-1",player_id:"binding-1",country_id:1,
        game_date:"2200.01.05",revision:1,status:"ok",data:{mode:"singleplayer",session_generation:"1"}};
    }
    calls.push({ method, args });
    return { protocol_version: 1, request_id: "1", session_id: args.sessionId,
      player_id: args.playerId, country_id: 1, game_date: "2200.01.05", revision: 1,
      status: method === "queue_construction" ? receipt.status : "preference_queued",
      data: method === "queue_construction" ? receipt : {} };
  }
}, { toolMode:"full", logEnabled: false });

const client = new Client({ name: "schema-test", version: "1" });
const [front, back] = InMemoryTransport.createLinkedPair();
await Promise.all([server.connect(back), client.connect(front)]);
try {
  const scope = { session_id: "game-1", player_id: "binding-1" };
  for (const [name, method, input] of [
    ["ai_player_set_research", "set_research", { area: "physics", tech_key: "tech_test" }],
    ["ai_player_queue_construction", "queue_construction", { planet_id: 4, construction_type: "district", construction_key: "district_test" }],
    ["queue_construction", "queue_construction", { planet_id: 4, construction_type: "building", construction_key: "building_test", zone_id: 2 }]
  ]) {
    for (const extra of [{}, { force: false }]) {
      const output=extra.force===false?{view:"records"}:{};
      const result = await client.callTool({ name, arguments: { ...scope, ...input, ...extra, ...output } });
      assert.ok(!result.isError);
      const call = calls.at(-1);
      assert.equal(call.args.parameters.view,undefined);
      if(output.view)assert.ok(result.content[0].text.startsWith("[["));
      assert.equal(call.method, method);
      // Omitted research force retains the native selection default. A standalone
      // cancellation shares this schema and must not synthesize force.
      assert.equal(call.args.parameters.force, method === "set_research" ? extra.force : extra.force ?? true);
      assert.equal(call.args.sessionId, scope.session_id);
      assert.equal(call.args.playerId, scope.player_id);
      if (method === "queue_construction") {
        assert.deepEqual(result.structuredContent.data, receipt);
        assert.equal(result.structuredContent.status, receipt.status);
        assert.equal(result.structuredContent.state_revision, 1);
      }
    }
  }
  assert.equal(calls.length, 6);
  for (const name of ["ai_player_queue_construction", "queue_construction"]) {
    for (const input of [
      { construction_type: "building", construction_key: "building_foundry_1" },
      { construction_type: "district", construction_key: "district_generator", zone_id: 554 }
    ]) {
      const response = await client.callTool({ name, arguments: { ...scope, planet_id: 61, ...input } });
      assert.equal(response.isError, true);
      assert.equal(response.structuredContent.status, "invalid_request");
    }
    const schema = (await client.listTools()).tools.find(tool => tool.name === name).inputSchema;
    assert.match(schema.properties.zone_id.description, /Required for building.*get_planet_build_options/);
  }
  assert.equal(calls.length, 6, "invalid orders must not reach the bridge");
  assert.equal(preflights, 6, "exactly one session check per valid write, including aliases");
  console.log("Both aliases preserved pending order identity, planning dates, null submission and revision.");
  console.log("Both construction schemas describe and enforce the district/building zone rules.");
  console.log("Research and both construction tool names forwarded scope and force correctly (6/6).");
} finally {
  await Promise.all([client.close(), server.close()]);
}
});
