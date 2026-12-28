# Stellaris AI Player

**让 AI 和你同局经营另一个帝国。欢迎在这个基础上继续开发。**

**Build a Stellaris AI player on top of this project. Forks and new maintainers are welcome.**

Stellaris AI Player lets an LLM agent take over an independent AI empire through a local MCP server. Read live game state, issue native orders, check costs and outcomes, then hand control back to the game. Bring your own strategy and MCP client.

你可以让 DeepSeek Harness（DSH）等客户端接管指定的 AI 帝国，自己继续玩自己的国家。模型决定策略，游戏引擎校验并执行命令。插件能按原单号追踪结果，区分受理、扣费和完工，也能把控制权交还原生 AI。

| 想做什么 · Start here | 入口 · Links |
|---|---|
| 安装游玩 · Play | [正式版 1.9.1 · Release](https://github.com/WDRSJ/stellaris-ai-player/releases/tag/v1.9.1) · [中文安装指南](#玩家安装) · [English guide](https://github.com/WDRSJ/stellaris-ai-player/releases/download/v1.9.1/Stellaris-AI-Player-v1.9.1-Guide-EN.pdf) |
| 历史版本 · Earlier releases | [1.9.0](https://github.com/WDRSJ/stellaris-ai-player/releases/tag/v1.9.0) · [1.6.1](https://github.com/WDRSJ/stellaris-ai-player/releases/tag/v1.6.1) · [1.8.0 Preview 1](https://github.com/WDRSJ/stellaris-ai-player/releases/tag/v1.8.0-preview.1) |
| 继续开发 · Build or fork | [开发者入口 · Developer overview](docs/DEVELOPER-OVERVIEW.md) · [1.9.1 源码 · Source](https://github.com/WDRSJ/stellaris-ai-player/tree/v1.9.1) · [操作对照 · Action matrix](docs/actions/README.md) |

**Windows x64 · Stellaris 4.6.2 · Single-player + experimental private multiplayer.** Only the host needs a model. Both players need the same plugin build. Preview 1 has offline dual-instance coverage and has not been tested on two physical PCs.

如果你也想做群星 AI、MCP 工具或多人同步，欢迎直接复用原生接口、订单追踪或配对代码。可以独立发布自己的分支，无需等待我合并。请保留 [MIT 许可](LICENSE)和[第三方署名](THIRD-PARTY-LICENSES/NOTICE.md)。

**For developers** — [Start with the implementation map](docs/DEVELOPER-OVERVIEW.md). See the [1.9.1 verification record](https://github.com/WDRSJ/stellaris-ai-player/releases/download/v1.9.1/Stellaris-AI-Player-v1.9.1-Acceptance.json) for the checks performed on this build.

## 关于开发 · Development credits

![AI Developed](https://img.shields.io/badge/AI--Developed-Yes-8A2BE2)
[![ChatGPT](https://img.shields.io/badge/ChatGPT-OpenAI-10A37F)](https://chatgpt.com/)
[![Codex](https://img.shields.io/badge/Codex-OpenAI-412991)](https://github.com/codex)

**由人类主导，人工智能开发。**
*Human-directed, AI-developed.*

本项目由 [WDRSJ](https://github.com/WDRSJ) 发起、设计并完成初期维护。
除上游开源代码及第三方依赖外，几乎全部新增代码由人工智能在项目负责人的指导下编写和调试。

特别感谢 [ChatGPT](https://chatgpt.com/) 在架构设计、技术研究、开发规划和问题分析中的贡献，以及 [OpenAI Codex](https://github.com/codex) 在代码编写、功能实现、调试和实机验证中的贡献。

感谢 [DeepSeek](https://www.deepseek.com/) 模型和 DeepSeek Harness（DSH）在项目开发与实机验证中的贡献。开发期间，DeepSeek 通过 DSH 参与了源码修改、进度核对和问题排查。实机验证中，DSH 通过 MCP 读取战局、调用游戏操作并跟进原单，协助验证了跨月经营、联机重进后的建设进度和控制权交还。

DeepSeek models and DeepSeek Harness (DSH) contributed to code changes, progress reviews, and debugging. During live playtests, DSH used MCP to manage an empire across in-game months, track construction after a player rejoined, and return control to the game's AI.

> 一个由人类与人工智能共同开发，旨在让人工智能成为游戏玩家的项目。

---

本项目将本地 Stellaris 的游戏信息和操作入口提供给 MCP 客户端。模型决定如何经营帝国，游戏引擎负责合法性与执行。宿主会话工具和帝国授权相互独立。每次更换世界都要重新确认控制对象。

**1.9.1 正式版** 适用于 Windows x64、Stellaris 4.6.2（PE 时间戳 `0x6B12A621`）、协议 1。构建号见 [version.json](version.json)。上方鸣谢涉及历次开发和历史实测，本版测试范围见[验收记录](https://github.com/WDRSJ/stellaris-ai-player/releases/download/v1.9.1/Stellaris-AI-Player-v1.9.1-Acceptance.json)。请使用[各版本](https://github.com/WDRSJ/stellaris-ai-player/releases)配套的手册。

## 玩家安装

[中文快速上手](docs/MCP-Quickstart.md) · [中文玩家手册源文件](docs/Player-Guide.zh-CN.html) · [安装与恢复](m56/unified/README.zh-CN.md) · [现场操作单](m56/package/现场操作单.md)

单人玩家自己连接模型。私人联机双方应使用同一构建，只有房主需要连接模型。本版未用真实 DSH 持续经营，也未做跨电脑 Steam 联机实测。建议先用存档副本试玩。

1. **安装和启用**　先备份存档，退出游戏。运行发行包中的 `*-Setup.exe`，或解压 `*-Launcher.zip` 后在 [社区启动器 stl](https://github.com/Yidhar/stellaris-launcher/releases) 中导入直接含 `stl-plugin.json` 的目录。允许加载 DLL，在当前播放集勾选 **Stellaris AI Player**，从该启动器启动。安装器的 `--check` 可只读核对安装。
2. **连接 DSH**　单人或房主在已安装目录运行 `Host-DSH.cmd`，在 DSH Desktop 的“插件 → 添加插件”中导入 `logs\DSH-registration` 并启用。已有服务先检查路径、重连。可选的 `*-DSH-Skill.zip` 解压到项目的 `.dsh\skills\`，新会话中加载 [stellaris-ai-player 技能](docs/stellaris-ai-player/SKILL.md)。登记、加载技能和授予帝国控制权是三个独立步骤。也可使用支持本地 stdio MCP 的其他客户端。
3. **入局**　用存档副本核对游戏日期与名单。私人 Steam 联机双方各选不同的真人帝国，核对校验码、MOD 顺序、插件构建和配对。房主将第三个独立 AI 帝国交给模型。同伴只需安装并启用相同构建。
4. **授权、续办与交还**　下列指令逐条发送。先把“帝国全名”换成唯一目标。全权包括战争与外交，模型调用按客户端设置计费。DSH 按自身设置管理目标、策略和长期记忆。插件只提供当前授权下的观测、执行、等待和回执。

> 只读查询本局构建号、日期、模式、当前授权和可选独立 AI 帝国的名称、编号。联机核对双方配对，先不接管。

> /goal 仅在本局全权经营独立 AI 帝国「帝国全名」，保护真人帝国。联机仅用双方共同授予的能力。按实际效果跟进原单，结果不明不重发。等待相关变化，换局停止。

> 立即停止新增操作，保留已付款项目，交还给原生 AI。核对交还回执，报告未决订单，结束目标。联机核实双方同一步释放。

**掉线或旧档**　同局重连先用 `Host-Status.cmd` 检查连接，再核对本局、目标、权限和原单。读档、换局、身份变化后重新授权。暂停对话不代表交还。若 DSH 不可用，保留游戏运行，暂停目标，必要时断开该 MCP 服务。单人或房主在安装目录运行 `Host-Control.cmd`，核对国家编号，回车仅查看，输入 `Y` 请求交还。只适用于可核实的完整接管。未确认时保持停管，按原单号续查。

**升级或移除**　确认交还后退出游戏并关闭插件连接和 Exchange。游戏存档与 DSH 记忆另行备份。已有统一版可运行新版安装器选 `U` 并记下恢复编号。中断用 `--recover`，回退用 `--list-backups` 查目标后按提示 `--restore`。卸载前按[安装说明](m56/unified/README.zh-CN.md)移除对应 MCP 登记，再通过启动器卸载。

## English quick start

[English MCP setup](docs/MCP-Quickstart-EN.md) · [Player guide source](docs/Player-Guide.en.html) · [Build and maintenance](MAINTENANCE.md)

**1.9.1** targets Stellaris 4.6.2 on Windows x64. Private multiplayer remains available. Both players need the same build. Only the host connects a model. This build has not been tested with a live DSH goal or two PCs over Steam. Start with a save copy.

1. Back up your save and close the game. Run `*-Setup.exe` or import the unzipped Launcher folder containing `stl-plugin.json`. Allow DLLs and enable the plugin in the active community launcher playset.
2. In single player or on the host, run `Host-DSH.cmd` from the installed directory. Import `logs\DSH-registration` in DSH and enable the service. DSH manages goals and memory. The optional skill does not grant control.
3. Start with a save copy. In a private Steam game, check the build, mods, checksum and pairing. Both humans play their own empires. Choose a separate AI empire only after reading the roster.

> Check the current game and list independent AI empires. Stay read-only.

> /goal Manage only the independent AI empire “Exact empire name” in this game with full authority, including diplomacy and war. Track original orders, never replay uncertain writes and stop on a world change.

> Stop new orders, preserve paid work and return control to the game's AI. Verify release on both peers in the same simulation step in multiplayer.

On reconnect, verify the game, grant and pending orders. Reauthorize after loading a save. If DSH disconnects, keep the game running and pause the goal. Disconnect the MCP service if necessary. Run `Host-Control.cmd` on the host or in single player. Enter inspects the current full-control session. Type `Y` only after checking the country ID. Wait for confirmed handback. Before upgrading, back up saves and DSH memory separately, then quit the game. Use Setup's `--upgrade` and keep the backup ID. Use `--list-backups` to locate the matching restore command. Remove the MCP registration before uninstalling through the launcher.

## 从源码构建与接手

准备 Windows x64、Visual Studio 2022 桌面 C++ 与 CMake、.NET Framework 4.7.2+、PowerShell 7.3+、Node.js 22 x64 与 npm、Python 3.12+。生成 PDF 还需 Chrome 或 Edge。在仓库根目录运行下列命令。

```powershell
pwsh -NoProfile -File ./maintain.ps1 Package
```

本地构建、回归与验收入口见[维护说明](MAINTENANCE.md)。在 `artifacts/` 的对应版本目录核对 `*-Acceptance.json` 和 `SHA256SUMS.txt`。构建不发布到远程。接手前请读[兼容说明](maintenance/COMPAT.md)、[上游审计](docs/upstream/README.md)、[动作对照](docs/actions/README.md)和[变更记录](maintenance/changes.json)。

项目沿用 [MIT 许可](LICENSE)，第三方来源见 [NOTICE](THIRD-PARTY-LICENSES/NOTICE.md)。发行包内另附 Node.js 与各 npm 依赖的原始许可。本项目不分发游戏、MOD、社区启动器或 DSH Desktop。

---
## ❤️ 特别鸣谢 / Special Thanks

**Stellaris AI Player 的诞生与发展，离不开 [Yidhar](https://github.com/Yidhar) 及其开源项目所提供的大量宝贵成果。**

在本项目的开发过程中，我们从以下两个优秀的开源项目中学习、借鉴并复用了许多技术成果。

| 项目 | 鸣谢内容 |
|---|---|
| 🚀 [**Stellaris Launcher**](https://github.com/Yidhar/stellaris-launcher) | 为《群星》提供了优秀的社区启动器、DLL 插件加载机制、插件开发规范以及 MOD 和播放集管理能力，为本项目的部署与运行提供了重要基础。 |
| 🧠 [**Stellaris MCP**](https://github.com/Yidhar/stellaris-mcp) | 在游戏原生接口研究、SDK 构建、游戏信息读取、操作执行以及大语言模型与游戏交互方面提供了极具价值的技术成果和实现参考。 |

衷心感谢 **Yidhar** 以及所有为上述项目作出贡献的开发者。你们公开分享的研究成果、源代码和技术经验，为本项目节省了大量探索与重复开发的时间，让我们能够在已有成果的基础上继续探索大语言模型自主参与《群星》游戏的更多可能性。

我们同样希望通过开源 Stellaris AI Player，将自己的探索与成果回馈给社区，让更多开发者能够在此基础上继续创造。

如果你喜欢这个项目，也欢迎前往上述两个项目，为原作者点亮一颗 ⭐。

### English

**Stellaris AI Player would not be what it is today without the invaluable work of [Yidhar](https://github.com/Yidhar) and the contributors to the following open-source projects.**

- 🚀 [**Stellaris Launcher**](https://github.com/Yidhar/stellaris-launcher) — For providing an excellent community launcher, DLL plugin infrastructure, plugin development specifications, and support for managing mods and playsets.
- 🧠 [**Stellaris MCP**](https://github.com/Yidhar/stellaris-mcp) — For the invaluable research and implementation work on native game integration, SDK development, game-state access, command execution, and interaction between large language models and Stellaris.

We have learned from, adapted, and reused many of these technical achievements throughout the development of Stellaris AI Player.

Our sincere thanks go to **Yidhar** and everyone who contributed to these projects. Your willingness to share your research, source code, and technical knowledge has saved us countless hours of exploration and made it possible to build upon your work.

By open-sourcing Stellaris AI Player, we hope to give back to the community and help others explore new possibilities for autonomous AI players in Stellaris.

If you enjoy this project, please consider visiting the original projects and giving them a ⭐ as well.

---

## 维护者的话 · A note from the author

我想在《群星》里和一个能自己经营帝国的 AI 同局游玩。受个人时间和资金限制，我决定停止主动开发。把源码、实测结果和没解决的问题留在这里，希望下一个有同样想法的人能少走一些弯路。欢迎把它做得更好。

I wanted to play Stellaris alongside an AI that could run its own empire. I’ve stopped active development because my time and budget are limited. I’m sharing the code, test results and known gaps so the next person with the same idea can start further along. I’d love to see what you build.
