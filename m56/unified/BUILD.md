# Stellaris AI Player

本项目将本地 Stellaris 的游戏信息和操作入口提供给 MCP 客户端。模型决定如何经营帝国，游戏引擎负责合法性与执行。宿主会话工具和帝国授权相互独立。每次更换世界都要重新确认控制对象。

当前源码面向 Windows x64、Stellaris 4.6.2 的 PE 时间戳 0x6B12A621、Stellaris 社区启动器 stl 0.1.15 及协议 1。源码可见、构建通过、单机实测、双机实测及正式支持是不同状态。本源码包不附现场验收结果。

## 玩家安装

使用发布者提供的 `*-Setup.exe` 可直接安装到当前用户的游戏文档插件目录。已有社区启动器也可从 `*-Launcher.zip` 安装。包内含 Node.js 和生产依赖，Peer 无需另装 DSH。按照[社区启动器插件规范](https://github.com/Yidhar/stellaris-launcher/blob/v0.1.15/docs/PLUGINS.md)，DLL 由启动器按当前播放集加载，安装器不会代为启用。可先运行安装器的 `--check` 只读核对文件。请查看[玩家说明](README.zh-CN.md)和[现场操作单](../package/现场操作单.md)。

## 从源码构建

在 Windows x64 上准备 Visual Studio 2022 的 C++ 桌面开发工具和 CMake 组件、Windows .NET Framework 4.7.2 或更高版本、PowerShell 7.3 或更高版本、Node.js 22 x64 与 npm、Python 3.12 或更高版本。MinHook 和 nlohmann/json 源码随项目提供。

在项目根目录使用 PowerShell 执行以下命令。`--node-root` 指向要随插件分发的独立 Windows x64 Node.js 目录，其中须同时存在原版 `node.exe` 和完整 `LICENSE`。也可显式设置构建进程变量 `STELLARIS_AI_NODE_ROOT`。打包不会从 DSH Desktop 或 PATH 自动挑选运行时。

```powershell
npm ci --prefix mcp-server --include=dev --ignore-scripts
pwsh -NoProfile -File m56/build.ps1
python -B m56/unified/build.py --node-root "<Node.js 解压目录>"
```

构建产物位于 `build/<构建号>/deploy/run-*/`。打包脚本生成安装器、启动器 ZIP、`source.zip` 和本次文件检查记录。它会比较归档和内嵌载荷的字节。它不会执行安装器或启动游戏。建议日常使用根目录的 [一键维护入口](../../MAINTENANCE.md)。在安装社区启动器的机器上加 -Previous 并指定旧版 Launcher.zip 可验证隔离升级与回退。

只导出源码时使用 `python -B m56/unified/build.py --source-only`。该入口从生产目录和许可文件生成独立源码树，不依赖旧版归档。导出时检查 CMake 构建单元、原生引用、预计生成的 TypeScript 模块路径、动作位图容量、默认配置及 npm 锁文件。公开发布请使用该源码树，并单独附上通过验收的安装器和启动器包。工作区内的存档、终端日志、凭据及运行证据均应留在本地。

## 代码与许可

原生插件位于 `bridge`，双端观察源位于 `m51`，MCP 服务位于 `mcp-server/src`，部署和宿主工具位于 `m56/unified`，可选的双端记录交换程序位于 `m56/exchange`。只读核对已生成的 Steam Host 双端归档可使用 `python -B m56/current/paired_report.py <Host控制记录路径>`。

项目沿用 MIT 许可，详见 `LICENSE` 和 `THIRD-PARTY-LICENSES/NOTICE.md`。发行包内另附 Node.js 与各 npm 依赖的原始许可。本项目不分发游戏、MOD、社区启动器或 DSH Desktop。
