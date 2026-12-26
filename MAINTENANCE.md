# 日常维护

GitHub Desktop 和 Codex 打开同一仓库。用 Desktop 的 Fetch origin 和 Pull，或执行 `./maintain.ps1 Update`。仅干净的 main 会快进，存在本地修改时只获取远程更新。用功能分支或直接在本地修改，检查差异后由 WDRSJ 提交并推送。仓库本身就是发布源码，不需要再导入或解压源码包。README.md、LICENSE、THIRD-PARTY-LICENSES、特别鸣谢及 AI 声明只随人工编辑变更。不要覆盖或移动现有标签。

## Windows x64

准备 VS 2022 桌面 C++ 与 CMake、.NET Framework 4.7.2+、PowerShell 7.3+、Python 3.12+、Node.js 22+ 和 npm。以下命令从仓库根目录执行。

- `pwsh -File maintain.ps1` 从锁文件恢复依赖，编译 Release x64 DLL、TypeScript 与 Exchange，跑 MCP、原生与 Exchange 的 TLS 回环回归，生成并逐字节检查安装器、启动器包和白名单源码包，发现两种模式的 MCP 接口。输出在 artifacts。默认从 Node 官网取 Windows x64 运行时和许可证，也可用 -NodeRoot 指向独立发行目录。
- `./maintain.ps1 Check` 只编译与回归。可加 -KeepBuild 保留中间文件。-Isolated 用本机 stl 在临时目录验证安装及卸载。-Previous 指定此前 Launcher.zip，增加升级和恢复。均不动正式插件。
- `./maintain.ps1 Clean -Preview` 预览。去掉 -Preview 清理生成物与依赖，加 -Artifacts 也清本地成品。不会清除 .local、正式插件、存档或远端历史。构建失败时保留日志。
- 游戏更新前执行 `./maintain.ps1 Snapshot`，更新后执行 `./maintain.ps1 Compare`。保留旧样本，按[适配说明](maintenance/COMPAT.md)核对变化。仅在原生 ABI 证据齐备后更新 SDK 和版本。不要用改时间戳的方式假装兼容。DLC、MOD、Performance 都不是构建依赖。
- 本机游戏载入测试副本后运行 `./maintain.ps1 Live`。只读结果不代表桌面 Goal 或联机通过。手工场景见[现场操作单](m56/package/现场操作单.md)。

## 发行

本地打包使用 Chrome 或 Edge 在独立的无头进程中生成中英文 PDF，也可设置进程环境变量 `CHROME_BIN` 指定浏览器。玩家无需安装此构建依赖。手册和 MCP 快速接入说明的源文件在 `docs/`。填写 `maintenance/changes.json` 时把 `target` 设为本次版本，`base` 设为上一发行版，避免本地缺标签时漏掉手写说明。

1. 可在 maintenance/changes.json 填写上版号和中英变更对。没有本轮条目时，完整 Git 仓库按上一个版本标签与本次提交间的模块差异生成双语摘要。执行 `./maintain.ps1 Version -Version x.y.z`，新游戏目标才加 -Game x.y.z。日期构建号自动生成，也可用 -BuildId 指定。检查通过后运行默认构建。直接改 version.json 时用 `python -B maintenance/version.py sync` 同步受管字段。
2. 在 Desktop 审阅源码与工作流，按 AGENTS.md 署名并推至 main。PR 只运行构建。main 成功且版本从未打标或建立草稿时，GitHub Actions 自动创建指向本次提交的草稿。也可手动选择 Actions 中的 draft。只读构建作业不持有发行权限，草稿作业只使用 GitHub 内置令牌。无须另建 PAT。
3. 审阅双语说明和附件，填写真实测试范围。发布前若 main 又变动，旧草稿仍指向原提交，检查目标后决定是否另起版本。只由维护者在 GitHub 点 Publish。回退从 Releases 取同版或旧版安装包，按[安装说明](m56/unified/README.zh-CN.md)操作。

## 证据边界

1.5.52 的单人隔离档已验证直接 MCP 读档及观察续读。此前 DSH 真实经营、跨月、事件、交还，另有无底稿造舰、改件和补员中移动的单人场景。新原生变更需重新做受影响的实机检查。玩家全部操作等价性与 MOD 变体覆盖尚未证实。

1.5.55 在 4.6.2 原版双机 Steam 热加入后完成完整接管、忙槽科研替换、建设实扣与完工、市场交易、双向外交、设计造舰、移动和补员归队、跨月经营及 DSH 连接器重启续办。自然语言交还后双方同一步解除控制，两笔在建项目按原单完工，原生 AI 新启用法令。期间一次 Steam 通信中断后继续执行，未观察到 OOS。用 m56/current/paired_report.py 核验编号封存记录，游戏效果另查原单和存档。

1.5.56 在 4.6.2 原版双机读取同一测试战局后，首笔造舰双方同队列且各记录一次实扣，船已交付。客机退回主菜单再加入，房主仍为同一次载入。DSH 核对原单并重新取得完整授权，完成舰队合并、科研、传统、区划与造舰。交还时双方同一步清零，另一在建区划随后双端确认完工，存档显示原生 AI 更新了资源目标。重进后的交还记录完整，未观察到新失步。重进前的城市区划由 6 增至 7，但原单仍显示已受理。

1.5.57 在 4.6.2 原版双机复验通过。客机在城市区划施工中退回菜单再加入，DSH 重新接管，双方跟踪同一队列项至区划由 7 增至 8，原单确认完工，500 矿物仅扣一次。重进后舰队改装双端执行并确认完成。双方在 8021101 步同步交还，原生 AI 新增建设，双端记录已封存，未观察到失步。若离线期间队列项已消失，不能单凭消失判作完工。换档不恢复旧授权。其他在途业务跨重进、补员归队配额、多人事件和战斗仍需对应实机证据。

1.6.0 增加升级后的旧 MCP 自动重连。若 DSH 报名单无法核实，先核对房主游戏和 DSH 服务实际加载的构建，再检查 Steam 配对。不要重发已受理订单。
