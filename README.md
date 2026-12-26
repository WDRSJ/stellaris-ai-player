# Stellaris AI Player

**让 AI 和你同局经营另一个帝国。欢迎在这个基础上继续开发。**

**Build a Stellaris AI player on top of this project. Forks and new maintainers are welcome.**

Stellaris AI Player lets an LLM agent take over an independent AI empire through a local MCP server. Read live game state, issue native orders, check costs and outcomes, then hand control back to the game. Bring your own strategy and MCP client.

你可以让 DeepSeek Harness（DSH）等客户端接管指定的 AI 帝国，自己继续玩自己的国家。模型决定策略，游戏引擎校验并执行命令。插件能按原单号追踪结果，区分受理、扣费和完工，也能把控制权交还原生 AI。

| 想做什么 · Start here | 入口 · Links |
|---|---|
| 安装游玩 · Play | [稳定版 1.6.1 · Stable](https://github.com/WDRSJ/stellaris-ai-player/releases/tag/v1.6.1) · [中文安装指南](#玩家安装) · [English guide](https://github.com/WDRSJ/stellaris-ai-player/releases/download/v1.6.1/Stellaris-AI-Player-v1.6.1-Guide-EN.pdf) |
| 试用新功能 · Try the preview | [1.8.0 Preview 1 · 下载、实测范围和已知问题](https://github.com/WDRSJ/stellaris-ai-player/releases/tag/v1.8.0-preview.1) |
| 继续开发 · Build or fork | [开发者入口 · Developer overview](docs/DEVELOPER-OVERVIEW.md) · [1.8.0 源码 · Source](https://github.com/WDRSJ/stellaris-ai-player/tree/v1.8.0-preview.1) · [操作对照 · Action matrix](https://github.com/WDRSJ/stellaris-ai-player/blob/v1.8.0-preview.1/docs/actions/README.md) |

**Windows x64 · Stellaris 4.6.2 · Single-player + experimental private multiplayer.** Only the host needs a model. Both players need the same plugin build. Preview 1 has offline dual-instance coverage and has not been tested on two physical PCs.

如果你也想做群星 AI、MCP 工具或多人同步，欢迎直接复用原生接口、订单追踪或配对代码。可以独立发布自己的分支，无需等待我合并。请保留 [MIT 许可](LICENSE)和[第三方署名](THIRD-PARTY-LICENSES/NOTICE.md)。

**For developers** — `main` carries the 1.6.1 stable code. Start from [the preview tag](https://github.com/WDRSJ/stellaris-ai-player/tree/v1.8.0-preview.1) for the latest implementation, including batched reads, event-driven waits and multiplayer fixes. You can reuse individual modules or publish your own fork under the applicable licenses.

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

当前源码面向 Windows x64、Stellaris 4.6.2 的 PE 时间戳 0x6B12A621、Stellaris 社区启动器 stl 0.1.15 及协议 1。源码可见、构建通过、单机实测、双机实测及正式支持是不同状态。本源码包不附现场验收结果。

## 玩家安装

**第一次使用** · [下载 1.6.1 中文玩家手册（PDF）](https://github.com/WDRSJ/stellaris-ai-player/releases/download/v1.6.1/Stellaris-AI-Player-v1.6.1-Guide-zh-CN.pdf) · [在线阅读安装与连接说明](m56/unified/README.zh-CN.md)

可使用 DSH 或其他支持本地 MCP（stdio）和工具调用的客户端。单人由自己连接模型，联机时只需房主连接，朋友安装并启用同版插件即可。

**New players** · [Download the English player guide (PDF)](https://github.com/WDRSJ/stellaris-ai-player/releases/download/v1.6.1/Stellaris-AI-Player-v1.6.1-Guide-EN.pdf) · [MCP setup and sample configuration](https://github.com/WDRSJ/stellaris-ai-player/releases/download/v1.6.1/MCP-Quickstart-EN.md)

Use DSH or another client that supports local MCP (stdio) and tool calls. In multiplayer, both players enable the same plugin build. Only the host needs to connect a model.

使用发布者提供的 `*-Setup.exe` 可直接安装到当前用户的游戏文档插件目录。已有社区启动器也可从 `*-Launcher.zip` 安装。包内含 Node.js 和生产依赖，Peer 无需另装 DSH。按照[社区启动器插件规范](https://github.com/Yidhar/stellaris-launcher/blob/v0.1.15/docs/PLUGINS.md)，DLL 由启动器按当前播放集加载，安装器不会代为启用。可先运行安装器的 `--check` 只读核对文件。请查看[玩家说明](m56/unified/README.zh-CN.md)和[现场操作单](m56/package/现场操作单.md)。

## 从源码构建

在 Windows x64 上准备 Visual Studio 2022 的 C++ 桌面开发工具和 CMake 组件、Windows .NET Framework 4.7.2 或更高版本、PowerShell 7.3 或更高版本、Node.js 22 x64 与 npm、Python 3.12 或更高版本。MinHook 和 nlohmann/json 源码随项目提供。

在项目根目录使用 PowerShell 执行以下命令。`--node-root` 指向要随插件分发的独立 Windows x64 Node.js 目录，其中须同时存在原版 `node.exe` 和完整 `LICENSE`。也可显式设置构建进程变量 `STELLARIS_AI_NODE_ROOT`。打包不会从 DSH Desktop 或 PATH 自动挑选运行时。

```powershell
npm ci --prefix mcp-server --include=dev --ignore-scripts
pwsh -NoProfile -File m56/build.ps1
python -B m56/unified/build.py --node-root "<Node.js 解压目录>"
```

构建产物位于 `build/<构建号>/deploy/run-*/`。打包脚本生成安装器、启动器 ZIP、`source.zip` 和本次文件检查记录。它会比较归档和内嵌载荷的字节。它不会执行安装器或启动游戏。开发机历史版本的隔离升级检查另需以前的候选包和本地工具，默认关闭。

只导出源码时使用 `python -B m56/unified/build.py --source-only`。该入口从生产目录和许可文件生成独立源码树，不依赖旧版归档。导出时检查 CMake 构建单元、原生引用、预计生成的 TypeScript 模块路径、动作位图容量、默认配置及 npm 锁文件。公开发布请使用该源码树，并单独附上通过验收的安装器和启动器包。工作区内的存档、终端日志、凭据及运行证据均应留在本地。

## 代码与许可

原生插件位于 `bridge`，双端观察源位于 `m51`，MCP 服务位于 `mcp-server/src`，部署和宿主工具位于 `m56/unified`，可选的双端记录交换程序位于 `m56/exchange`。只读核对已生成的 Steam Host 双端归档可使用 `python -B m56/current/paired_report.py <Host控制记录路径>`。

项目沿用 MIT 许可，详见 `LICENSE` 和 `THIRD-PARTY-LICENSES/NOTICE.md`。发行包内另附 Node.js 与各 npm 依赖的原始许可。本项目不分发游戏、MOD、社区启动器或 DSH Desktop。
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
