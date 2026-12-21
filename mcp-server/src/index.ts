import { McpServer } from "@modelcontextprotocol/sdk/server/mcp.js";
import { MeteredStdio } from "./metrics.js";

import { LiteRuntime } from "./lite.js";
import { instructions, compactInstructions } from "./lite-instructions.js";
import { Continuity } from "./continuity.js";
import { readSettings } from "./config.js";
import { PipeClient } from "./pipe-client.js";
import { DesktopLink } from "./desktop-link.js";
import { registerHost, unifiedHostAvailable } from "./host-admin.js";
import type { RequestArguments } from "./protocol.js";
import { registerTools } from "./tools.js";
import { buildId } from "./protocol.js";

async function main(): Promise<void> {
  const settings = readSettings();
  const lite = new LiteRuntime(settings);
  const link = new DesktopLink();
  class DesktopPipe extends PipeClient {
    override async request(method: string, args: RequestArguments) {
      const reply = await super.request(method, args);
      link.gameReply(reply);
      return reply;
    }
  }
  const client = new DesktopPipe(settings, () => { link.disconnected(); lite.lost(); },new Continuity());
  const hostAvailable=unifiedHostAvailable();
  const guidance=settings.toolMode==="full"?instructions:compactInstructions;
  const server = new McpServer({ name: "stellaris-ai-player", version: "1.0.0-"+buildId }, {
    instructions:guidance+(hostAvailable?"\nUse ai_player_host_session only for local host administration. Empire control never grants menu, save or clock control.":"")
  });
  const transport=new MeteredStdio();
  transport.routes=registerTools(server, client, settings, lite, name=>transport.readOnly(name),hostAvailable);
  if(hostAvailable)registerHost(server,client);
  server.server.oninitialized = () => link.initialized(server.server.getClientVersion()?.name);
  server.server.onclose = () => { link.close(); lite.close(); client.close(); };

  const stop = () => {
    link.close();
    lite.close();
    client.close();
    void server.close().catch(error => {
      if (settings.logEnabled) console.error(`stellaris-ai-player: shutdown failed (${String(error)})`);
      process.exitCode = 1;
    });
  };
  process.once("SIGINT", stop);
  process.once("SIGTERM", stop);
  process.stdin.once("end", stop);

  await server.connect(transport);
}

main().catch(error => {
  console.error(`stellaris-ai-player: ${String(error)}`);
  process.exitCode = 1;
});
