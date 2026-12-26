# Stellaris AI Player 1.8.0 · MCP quick start

Windows x64 · Stellaris 4.6.2 · Build `M5.6-p0-20261226.4`

In single-player, connect your own model. Private multiplayer is available. Both players need the same build. Only the host connects a model. This version has not been tested on two physical PCs.

## Load the plugin

1. Exit the game. Run `Setup.exe`, or extract `Launcher.zip` and import the folder containing `stl-plugin.json` through the community launcher. Pick one method.
2. Allow DLL plugins and enable **Stellaris AI Player** in your active playset. Start the game from that launcher. Use a copy of a save for your first session.
3. Find the installed folder shown by Setup. The default under Documents is `Paradox Interactive\Stellaris\plugins\stellaris-ai-player`. Choose one connection method below.

## DeepSeek Harness (DSH)

1. Finish DSH Desktop setup. Choose a model that supports tool calls. If `stellaris-ai-player` is already registered, check the paths below and reconnect. Skip registration.
2. Run `Host-DSH.cmd` in the installed plugin folder. It prepares the registration files. In DSH, open **Plugins → Add plugin**, select `logs\DSH-registration` inside that folder and enable the service. Reopen DSH if needed.
3. To use automatic registration in place of step 2, enable `manage_dsh_registration` under `[mcp]` in the launcher's plugin settings. Enter a solo or hosted game. This option is off by default.

**Optional DSH skill** — Extract the separate `-DSH-Skill.zip` into `.dsh\skills\` at the root of your DSH project. For a Git project, use the repository root. Check for `.dsh\skills\stellaris-ai-player\SKILL.md`. Start a new chat in that project and ask “Load the stellaris-ai-player skill and explain its capabilities only.” The skill needs no global settings changes. It grants no control and does not register MCP. The prompts below also work without a project skill.

## Other MCP clients

Add a local **stdio** server named `stellaris-ai-player`. Use the complete installed path to `runtime\node.exe` as the command and the path to `mcp-server\dist\index.js` as the only argument. The client starts the bundled runtime. No open port or separate Node.js installation is needed.

For clients using `mcpServers`, merge this entry with existing servers. Replace both paths with your installed paths.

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

## Query, authorize and hand back

**Check the game.** In multiplayer, choose different human empires. Enter the game and send this from a new chat with the service enabled.

> Use only the stellaris-ai-player MCP. Show the build, date, mode, current permissions and the names and IDs of eligible independent AI empires. Check pairing in multiplayer. Read only. Do not take control.

Match the date, mode and empire list to your game. If only tool names appear, reconnect this service and try again. DSH users can run `Host-Status.cmd` to inspect `game_pipe_open` and `game_process_confirmed`. Verify the actual game reply.

**Grant control.** Replace EMPIRE NAME with one unique name. For duplicates, check the capital or another visible detail first. This grants all available player actions, including diplomacy and war. State any limits before granting control. In other clients, put the text after `/goal` into their persistent task feature.

> /goal In this game only, take full control of the independent AI empire “EMPIRE NAME” until I stop you. Decide from visible conditions. In multiplayer use all jointly supported permissions. Leave human empires alone. Track original orders and never resend uncertain ones. Wait for relevant changes when idle. Stop on a game change.

DSH makes decisions and handles memory under your existing settings. The plugin supplies current observations, receipts and change notifications. Keep the client and goal active. You choose when to unpause the game. After a disconnect, verify the game, permissions and original orders. A new game, a reload or an identity change requires new authorization. Provider charges may apply.

**Hand back before exiting.** Send this even if orders are pending.

> Stop new actions now. Preserve paid projects. Return this empire to the game AI. Verify release on both sides in multiplayer. Report release status and pending orders, then end this goal.

Wait for confirmation that the native AI has control. Both peers must confirm release on the same simulation step. Pausing a goal, closing a chat or disconnecting cannot establish release. If uncertain, stay stopped and check the original handback ID. See the player guide for upgrades and rollback.

**If DSH disconnects**, keep the game open. Pause any active DSH goal and disconnect this MCP service if needed. Run `Host-Control.cmd` from the installed folder. Check the game and `country_id`. At the prompt, press Enter to view only or type `Y` and press Enter to request handback. Look for “Handback confirmed.” It works for full single-player control and multiplayer `full_strategy` without a model. It cannot take control or change game speed. If release is unconfirmed, check the original release ID. Multiplayer still requires both peers to confirm.

## Upgrade or remove

After handback, exit the game and close the plugin connection and Exchange. Back up any DSH memory separately using your client's available options. Plugin backups cover settings and operational records. Run the new installer, enter `U` to upgrade an existing unified package and keep the restore ID. To roll back, use `--list-backups` and follow its `--restore` instructions. Reconnect and check your game. To remove the plugin, delete a manual DSH registration in DSH. For managed registration, close Desktop and run `Remove-DSH.cmd` first. Then uninstall the plugin in the community launcher.
