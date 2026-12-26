# Building a Stellaris AI agent with MCP

[中文入口](../README.md) · [Preview source](https://github.com/WDRSJ/stellaris-ai-player/tree/v1.8.0-preview.1) · [Windows downloads and test notes](https://github.com/WDRSJ/stellaris-ai-player/releases/tag/v1.8.0-preview.1) · [MCP client setup](https://github.com/WDRSJ/stellaris-ai-player/blob/v1.8.0-preview.1/docs/MCP-Quickstart-EN.md)

**从这里接手。** GitHub 默认分支保留 1.6.1 稳定版代码。要接续最新功能，请从 `v1.8.0-preview.1` 创建自己的开发分支。下表链接都指向这份预览源码。先在隔离存档里读取战局，核对帝国身份，再测试订单和交还。欢迎复用单个模块、发布自己的分支或在 Issues 分享成果。

If you want an LLM to play an independent empire while you play your own, start with the native bridge and the order lifecycle. Keep policies, planning and long-term memory in your agent. The game and its DLL run locally on Windows x64. The MCP client communicates over stdio.

## Start from the tested revision

Fork the repository on GitHub. In a clone of your fork, fetch the preview tag directly from this project. This also works when the fork only copied the default branch.

```powershell
git fetch https://github.com/WDRSJ/stellaris-ai-player.git refs/tags/v1.8.0-preview.1
git switch -c my-stellaris-agent FETCH_HEAD
git rev-parse HEAD
```

The starting commit is `4c78496ee625899423b02277acd90d66ac352d05`. The preview was published after that snapshot, so its source still describes a local release candidate. See the [release page](https://github.com/WDRSJ/stellaris-ai-player/releases/tag/v1.8.0-preview.1) for publication status. The standalone Source.zip on that page also builds without Git metadata.

Follow the [build prerequisites](https://github.com/WDRSJ/stellaris-ai-player/blob/v1.8.0-preview.1/MAINTENANCE.md). Run `pwsh -File maintain.ps1 Check` for regression checks and `pwsh -File maintain.ps1 Package -VerifySource` for packaging and a clean rebuild. The installer checks require Stellaris to be closed.

## Reuse the part you need

| Goal | Start with | What to preserve |
|---|---|---|
| Connect a new MCP client | [Protocol](https://github.com/WDRSJ/stellaris-ai-player/blob/v1.8.0-preview.1/mcp-server/protocol.json), [tool registration](https://github.com/WDRSJ/stellaris-ai-player/blob/v1.8.0-preview.1/mcp-server/src/tools.ts), [compact tools](https://github.com/WDRSJ/stellaris-ai-player/blob/v1.8.0-preview.1/mcp-server/src/model-layer.ts) | Query the session and current tool schemas. Bind a visible, eligible AI country before asking for control. |
| Read live game state efficiently | [Batches and views](https://github.com/WDRSJ/stellaris-ai-player/blob/v1.8.0-preview.1/mcp-server/src/observation.ts), [content index](https://github.com/WDRSJ/stellaris-ai-player/blob/v1.8.0-preview.1/mcp-server/src/content-index.ts) | Follow continuations. Different reads may span dates. Refresh costs and eligibility before writing. |
| Wake an agent on changes | [Runtime](https://github.com/WDRSJ/stellaris-ai-player/blob/v1.8.0-preview.1/mcp-server/src/lite.ts), [wait tests](https://github.com/WDRSJ/stellaris-ai-player/blob/v1.8.0-preview.1/mcp-server/test/wait-170.mjs) | Keep event cursors and distinguish a timeout from an event. |
| Submit a native command | [Stellaris SDK](https://github.com/WDRSJ/stellaris-ai-player/blob/v1.8.0-preview.1/bridge/include/sdk/stellaris_sdk.hpp), [DLL dispatch](https://github.com/WDRSJ/stellaris-ai-player/blob/v1.8.0-preview.1/bridge/src/dll_main.cpp), [operations](https://github.com/WDRSJ/stellaris-ai-player/blob/v1.8.0-preview.1/bridge/include/core/operations.hpp) | Retain game validation, visibility and human-player isolation. Recheck native layouts for each game build. |
| Resume after interruption | [Order book](https://github.com/WDRSJ/stellaris-ai-player/blob/v1.8.0-preview.1/mcp-server/src/order-book.ts), [dependencies](https://github.com/WDRSJ/stellaris-ai-player/blob/v1.8.0-preview.1/mcp-server/src/batch-orders.ts), [continuity](https://github.com/WDRSJ/stellaris-ai-player/blob/v1.8.0-preview.1/mcp-server/src/continuity.ts) | Query the original ID after an uncertain submission. Check payment, queue and final effects separately. Reauthorize after loading. |
| Work on multiplayer synchronization | [Host MCP](https://github.com/WDRSJ/stellaris-ai-player/blob/v1.8.0-preview.1/mcp-server/src/p0.ts), [paired control](https://github.com/WDRSJ/stellaris-ai-player/blob/v1.8.0-preview.1/bridge/include/core/p0_control.hpp), [Steam transport](https://github.com/WDRSJ/stellaris-ai-player/blob/v1.8.0-preview.1/bridge/src/core/steam_pair.cpp), [paired tests](https://github.com/WDRSJ/stellaris-ai-player/blob/v1.8.0-preview.1/scripts/test_m56_paired_protocol.cpp) | Confirm both humans, the third empire, common permissions and the shared execution step. Verify handback on both sides. |

## Good first contributions

1. **Large empires.** Check that paginated colony and diplomacy reads return each visible ID exactly once in a paused save. Test a modded game and record the actual response sizes.
2. **Missing player actions.** Pick one gap in the [action matrix](https://github.com/WDRSJ/stellaris-ai-player/blob/v1.8.0-preview.1/docs/actions/README.md), such as leaving an archaeological dig. Find the native eligibility check, command and observable effect before exposing a write.
3. **Multiplayer.** Test a paid reinforcement during a fleet reorganization and reconnect. Compare the original order, cost, ship count and final quota on both PCs. See the [paired report reader](https://github.com/WDRSJ/stellaris-ai-player/blob/v1.8.0-preview.1/m56/current/paired_report.py).
4. **Agent cost.** Compare the same scenario with full reads and event-driven waits. Report model, calls, tokens and missed decisions. No real-model cost reduction has been established for this preview.

The single-player campaign reached 2300 across restarts with native AI running the later years. The preview’s multiplayer regression used two protocol instances on one machine. Neither result establishes unattended model play for a century or real Steam lockstep.

## Share your work

Independent forks are welcome. You can [open an issue](https://github.com/WDRSJ/stellaris-ai-player/issues/new) linking your fork, the game build, what works and what remains untested. Remove tokens, account IDs, local paths and private saves from reports. The original author cannot promise reviews or merges.

Retain the [MIT license](../LICENSE) and [third-party notices](../THIRD-PARTY-LICENSES/NOTICE.md). Check the [upstream research notes](https://github.com/WDRSJ/stellaris-ai-player/blob/v1.8.0-preview.1/docs/upstream/README.md) for provenance and reuse restrictions. Supply your own licensed game installation.
