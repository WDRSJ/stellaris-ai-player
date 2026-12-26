# Stellaris AI Player 1.7.0 · MCP quick start

Windows x64 · Stellaris 4.6.2 · Build M5.6-p0-20261226.3

Install the plugin with Setup.exe or import the extracted Launcher.zip folder in the stl community launcher. Allow DLL loading, enable Stellaris AI Player in the active playset and start the game from that launcher. Both players need the same build. Only the host connects a model. In single-player, connect it yourself.

## DeepSeek Harness (DSH)

1. Finish DSH Desktop setup. Choose a model that can chat and call tools. If you already have a stellaris-ai-player service, check its paths below and reconnect it instead of adding another one.
2. Open the folder shown by the installer. The default location under Documents is `Paradox Interactive\Stellaris\plugins\stellaris-ai-player`. Run `Host-DSH.cmd`.
3. In DSH, choose Plugins → Add plugin. Select the installed plugin's `logs\DSH-registration` folder, confirm the import and enable the service. Reopen DSH if necessary.
4. Alternatively, enable `manage_dsh_registration` under `[mcp]` in the launcher's plugin settings and enter a solo or hosted game. This optional auto-registration feature is off by default. Use one registration method only.

## Other MCP clients

Add a local **stdio** server named `stellaris-ai-player`. Use the full path to the bundled `runtime\node.exe` as the command. Pass the full path to `mcp-server\dist\index.js` as a single argument. Use the installed files. No separate Node.js installation or server URL is necessary.

For clients using the mcpServers format, merge this example into the existing configuration. Replace both paths with the actual paths on your PC. Keep your other servers.

```json
{
  "mcpServers": {
    "stellaris-ai-player": {
      "command": "D:/Player/Documents/Paradox Interactive/Stellaris/plugins/stellaris-ai-player/runtime/node.exe",
      "args": ["D:/Player/Documents/Paradox Interactive/Stellaris/plugins/stellaris-ai-player/mcp-server/dist/index.js"]
    }
  }
}
```

## Connect, play and hand back

Load a game. In multiplayer, wait for both players to select different human empires. In a new chat with the service enabled, send this first.

> Use only the stellaris-ai-player MCP tools. Show the current plugin build, game date, game mode and eligible independent AI empires. Read only. Do not take control.

Check the date and empire names against your game. A tool list alone doesn't confirm a live connection. Check the installed paths and reconnect the service if needed. DSH users can run Host-Status.cmd to check game_pipe_open and game_process_confirmed.

Replace EMPIRE NAME with the exact name. Keep the initial DSH goal command as written or use the text after it in your client's persistent task feature.

> /目标 In this game, take full control of the independent AI empire “EMPIRE NAME” until I ask you to stop. Use all supported player actions. Leave human empires under human control. In multiplayer use all permissions supported by both peers. Decide what to do based on current conditions. Track existing orders and never resend one if its result is uncertain.

Let time advance. When finished, send this before exiting.

> Stop placing orders now. Keep paid projects in progress. Return the empire to the game's AI. Verify the handback on both sides in multiplayer, then end the goal.

Keep both players connected until handback is confirmed. Closing the chat or pausing a task alone won't hand control back.

## Fewer model calls during a campaign

Use this with your existing goal. It changes how the agent reads the game and checks orders. You still choose the empire and the extent of control.

> Group related reads with execute_batch and request the fields needed for the next choice. Use the game and mod descriptions in content when available. Keep the view token for updates. When nothing needs a decision, wait for events and orders. Check unclear results by original order ID. Avoid polling and opening a large answer again just to find one field.

Token Saver is optional. For long lists or batches, use `view=records`. Each line gives a path, a value and an optional array offset. Use a compressed reply directly when it contains enough evidence. For a missing item, combine `refresh_view` with `read_index`. Check actual spending with your model provider.

Set `track=true` on the first batch and keep each page’s `view_token`. Pass `next_batch` for a continuation and use `since_view` for changes. Follow `next_receipt` for orders. If a token expires, verify the game and empire before reading again with the original filters or order IDs.
