# Building a Stellaris AI agent with MCP

[中文入口](../README.md) · [Build and verification](../MAINTENANCE.md) · [MCP client setup](MCP-Quickstart-EN.md)

**从这里接手。** 这份源码对应 1.9.0。先在隔离存档里读取战局，核对帝国身份，再测试订单和交还。

If you want an LLM to play an independent empire while you play your own, start with the native bridge and the order lifecycle. Keep policies, planning and long-term memory in your agent. The game and its DLL run locally on Windows x64. The MCP client communicates over stdio.

## Follow a player request

For compact menus, start with [player-tools.ts](../mcp-server/src/player-tools.ts) and [player-menu.ts](../mcp-server/src/player-menu.ts). Visible keys can be joined to [local definitions](../mcp-server/src/content-visible.ts). Scripts supply context. The engine decides availability. For a paid ship, use the original receipt and [live ship locations](../bridge/include/domains/fleet_locations.hpp) together. A missing ship can have several explanations.

## Reuse the part you need

| Goal | Start with | What to preserve |
|---|---|---|
| Connect a new MCP client | [Protocol](../mcp-server/protocol.json), [tool registration](../mcp-server/src/tools.ts), [compact tools](../mcp-server/src/model-layer.ts) | Query the session and current tool schemas. Bind a visible, eligible AI country before asking for control. |
| Read live game state efficiently | [Batches and views](../mcp-server/src/observation.ts), [content index](../mcp-server/src/content-index.ts) | Follow continuations. Different reads may span dates. Refresh costs and eligibility before writing. |
| Wake an agent on changes | [Runtime](../mcp-server/src/lite.ts), [wait tests](../mcp-server/test/wait-170.mjs) | Keep event cursors and distinguish a timeout from an event. |
| Submit a native command | [Stellaris SDK](../bridge/include/sdk/stellaris_sdk.hpp), [DLL dispatch](../bridge/src/dll_main.cpp), [operations](../bridge/include/core/operations.hpp) | Retain game validation, visibility and human-player isolation. Recheck native layouts for each game build. |
| Resume after interruption | [Order book](../mcp-server/src/order-book.ts), [dependencies](../mcp-server/src/batch-orders.ts), [continuity](../mcp-server/src/continuity.ts) | Query the original ID after an uncertain submission. Check payment, queue and final effects separately. Reauthorize after loading. |
| Work on multiplayer synchronization | [Host MCP](../mcp-server/src/p0.ts), [paired control](../bridge/include/core/p0_control.hpp), [Steam transport](../bridge/src/core/steam_pair.cpp), [paired tests](../scripts/test_m56_paired_protocol.cpp) | Confirm both humans, the third empire, common permissions and the shared execution step. Verify handback on both sides. |

## Good first contributions

1. **Large empires.** Check that paginated colony and diplomacy reads return each visible ID exactly once in a paused save. Test a modded game and record the actual response sizes.
2. **Missing player actions.** Pick one gap in the [action matrix](../docs/actions/README.md), such as leaving an archaeological dig. Find the native eligibility check, command and observable effect before exposing a write.
3. **Multiplayer.** Test a paid reinforcement during a fleet reorganization and reconnect. Compare the original order, cost, ship count and final quota on both PCs. See the [paired report reader](../m56/current/paired_report.py).
4. **Agent cost.** Compare the same scenario with full reads and event-driven waits. Report model, calls, tokens and missed decisions. No real-model cost reduction has been established for 1.9.0.

In the 1.8.0 preview, the single-player campaign reached 2300 across restarts with native AI running the later years. The preview’s multiplayer regression used two protocol instances on one machine. Neither result establishes unattended model play for a century or real Steam lockstep.

## Share your work

Independent forks are welcome. You can [open an issue](https://github.com/WDRSJ/stellaris-ai-player/issues/new) linking your fork, the game build, what works and what remains untested. Remove tokens, account IDs, local paths and private saves from reports. The original author cannot promise reviews or merges.

Retain the [MIT license](../LICENSE) and [third-party notices](../THIRD-PARTY-LICENSES/NOTICE.md). Check the [upstream research notes](../docs/upstream/README.md) for provenance and reuse restrictions. Supply your own licensed game installation.
