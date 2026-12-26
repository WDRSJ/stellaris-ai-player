import {hostMain} from "./mcp-server/dist/host-control.js";
hostMain().catch(()=>{
  console.error("状态未确认，请检查游戏和插件连接。 Unconfirmed. Check the game and plugin connection.");
  process.exitCode=1;
});
