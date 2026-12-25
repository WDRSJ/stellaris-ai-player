# Stellaris AI Player

唯一开发位置为 GitHub Desktop 的 WDRSJ/stellaris-ai-player 主仓库。先看 git status、version.json、[维护说明](MAINTENANCE.md) 和 [兼容说明](maintenance/COMPAT.md)。不从 release 或旧交接包回填源码。人工 README、MIT 及第三方署名原样维护。

- DSH 独立经营单人或多人局的授权 AI 帝国。提供玩家可见数据、原生条件、费用、操作、原单进度与结果。策略留给模型。隔离真人帝国，保留命令去重、原生拒绝和多人同步。无额外策略门槛，不要求多开客户端。
- 原生 DLL 在 bridge，SDK 位于 bridge/include/sdk。MCP 位于 mcp-server，联机协议在 bridge/include/core、mcp-server/src/p0* 和 m56/exchange。安装器和发行闭包在 m56/unified，版本与回归在 maintenance。
- 优先复用已验证路径、上游 Yidhar/stellaris-mcp、stellaris-launcher、公开研究和本机游戏脚本。只定向核对未知调用，遵守许可。受阻时记录证据并切换任务，随后回收。禁止猜参数、伪造结果、重复开发或把受理当完成。
- 用 pwsh -File maintain.ps1 统一验证。不得把本机资料、存档、密钥、日志或游戏内容放入公开源码。保留历史 Release。区分源码、构建、单人、真实 DSH、双机和正式支持。双机待办见维护说明。
- 每次 Codex 实际参与的提交保留 WDRSJ 为主作者，在提交说明末尾空一行加入标准 trailer `Co-authored-by: Codex <noreply@openai.com>`。不代为修改全局身份。
