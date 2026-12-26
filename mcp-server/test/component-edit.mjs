import {test} from "node:test";
import assert from "node:assert/strict";
import { Client } from "@modelcontextprotocol/sdk/client/index.js";
import { InMemoryTransport } from "@modelcontextprotocol/sdk/inMemory.js";
import { McpServer } from "@modelcontextprotocol/sdk/server/mcp.js";
import { registerTools } from "../dist/tools.js";

test("edit, validate and commit designs with either schema", async () => {
for(const toolMode of ["compact","full"]){
  const calls=[];
  const server=new McpServer({name:"design-fixture",version:"1"});
  const scope={session_id:"game-1",player_id:"observer-game-1"};
  registerTools(server,{
    async request(method,args){
      const state={protocol_version:1,request_id:"r1",...scope,country_id:1,game_date:"2200.01.01",revision:1,status:"ok"};
      if(method==="get_session")return {...state,data:{mode:"singleplayer",session_generation:"1"}};
      calls.push({method,args});
      const write=method==="update_ship_design";
      return {...state,data:{valid:true,design_id:7,new_design_id:null,native_in_place:write,
        revision_mode:args.parameters.revision_mode,submitted:write,readback_confirmed:write}};
    }
  },{toolMode,logEnabled:false});
  const client=new Client({name:"design-validator",version:"1"});
  const [front,back]=InMemoryTransport.createLinkedPair();
  await Promise.all([server.connect(back),client.connect(front)]);
  try {
    const draft={...scope,base_design_id:7,expected_version:"draft-1",revision_mode:"native_component_edit",
      quote_starbase_id:0,name:"abc",slots:[{section_index:0,slot_index:0,component_key:"SMALL_ARMOR_2"}]};
    const validate="ai_player_validate_ship_design";
    const save=toolMode==="compact"?"ai_player_save_design":"ai_player_update_ship_design";
    const write={...draft,commit:true,operation_id:"design.once",...(toolMode==="compact"?{op:"revise"}:{})};
    for(const [name,input] of [[validate,draft],[save,write]]){
      for(const wrong of [{quote_starbase_id:undefined},{slots:[]},{slots:[...draft.slots,...draft.slots]},
         {expected_version:undefined},{stage_index:1},{core_components:["a"]},{sections:[{section_index:0,section_key:"x"}]},
         {p0:true,country_id:1,player_id:"p0-game-1"},{player_id:"paired-read-game-1"}]){
        const count=calls.length;
        const result=await client.callTool({name,arguments:{...input,...wrong}});
        assert.equal(result.isError,true,JSON.stringify(wrong));
        assert.equal(calls.length,count);
      }
      const result=await client.callTool({name,arguments:input});
      assert.ok(!result.isError,JSON.stringify(result));
      assert.equal(calls.at(-1).method,name===save?"update_ship_design":"validate_ship_design");
      assert.equal(calls.at(-1).args.parameters.revision_mode,draft.revision_mode);
      assert.equal(calls.at(-1).args.parameters.quote_starbase_id,0);
      assert.deepEqual(calls.at(-1).args.parameters.slots,draft.slots);
      assert.equal(result.structuredContent.data.native_in_place,name===save);
    }
    assert.equal(calls.length,2);
    assert.equal(calls.at(-1).args.operationId,"design.once");
    console.log("PASS",toolMode,"single-player component edit, preview and commit, 18 rejected variants");
  }finally{await Promise.all([server.close(),client.close()]);}
}
});
