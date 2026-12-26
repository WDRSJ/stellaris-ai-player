import {test} from "node:test";
import assert from "node:assert/strict";
import { idlePreviousBuild } from "../../m56/unified/Host-DSH.mjs";

test("recognize an idle MCP after a host upgrade", async () => {
// An external Node runtime survived the directory swap in a two-player
// upgrade. Exercise the heartbeat filter without touching any processes.
const old={build:"M5.6-p0-20261225.1",client_identifies_dsh:true,probe:false,
  isolated_goal:false,game_pipe_open:false,game_pid:23852};
const build="M5.6-p0-20261225.2",scope={role:"host",pid:15148};
assert.equal(idlePreviousBuild(old,build,scope),true);
assert.equal(idlePreviousBuild({...old,game_pid:null},build,{...scope,role:"sp"}),true);
for(const override of [{build},{build:"unknown"},{probe:true},{isolated_goal:true},
  {client_identifies_dsh:false},{game_pipe_open:true},{game_pipe_open:undefined},
  {game_pid:scope.pid},{game_pid:0}])
  assert.equal(idlePreviousBuild({...old,...override},build,scope),false);
for(const role of ["peer","menu","unknown"])
  assert.equal(idlePreviousBuild(old,build,{...scope,role}),false);
assert.equal(idlePreviousBuild(old,build,null),false);
});
