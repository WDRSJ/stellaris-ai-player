import {test} from "node:test";
import assert from "node:assert/strict";
import {localControl} from "../dist/host-control.js";
import {buildId} from "../dist/protocol.js";

const id="release-old", session_id="mp-20",player_id="p0-mp-20";
const action={session_id,player_id,p0:true,country_id:0,operation_id:id,expected_world_id:"abc",
  scope:"full_strategy",confirm:true,planet_id:"all",expected_control_version:42};
const p0={role:"host",player_id,country_id:0,world_id:"abc",control_version:42,hold_operation_id:"hold-old",
  owner_verified:true,members_verified:true,world_verified:true,ai_verified:true,release_operation_id:id};
const stop="ai_player_release_construction_control";
const session=p=>({status:"ok",session_id,data:{is_multiplayer:true,build_id:buildId,
  p0:{...p0,...p},goal_next:{stop_tool:stop,stop_action:action}}});
function execution(overrides){
  const mask={research:false,construction:false};
  return {status:"ok",data:{p0:{...p0,release_confirmed:true,release_turn:27,peer_released_turn:27,
    released_turn:27,local_hold:mask,domain_hold:mask,...overrides},
    operation:{operation_id:id,release_confirmed:true,readback_confirmed:true,operation_phase:"completed",release_turn:27}}};
}
test("Host keeps country zero and the original joint release ID, checking both readbacks",async()=>{
  for(const override of [{},{world_id:"new"},{peer_released_turn:26},{release_operation_id:"other"},
    {domain_hold:{research:false,construction:true}},{release_confirmed:false}]){
    let releases=0;
    const result=await localControl(async(name,args)=>{
      if(name==="ai_player_get_session")return session();
      assert.equal(name,stop);assert.deepEqual(args,action);releases++;
      return execution(override);
    },async()=>true);
    assert.equal(result.confirmed,!Object.keys(override).length);assert.equal(releases,1);
  }
});
test("Peer, changed authorization, unverified empire or declined handback never writes",async()=>{
  for(const delta of [{role:"peer"},{hold_operation_id:"another"},{world_id:"other"},{control_version:43},
    {ai_verified:false},{owner_verified:false},{members_verified:false},{world_verified:false},null]){
    let count=0;
    const result=await localControl(async name=>{
      assert.equal(name,"ai_player_get_session");
      return session(count++?delta:{});
    },async()=>delta!==null);
    assert.equal(count,delta?2:1);assert.notEqual(result.confirmed,true);
  }
});
