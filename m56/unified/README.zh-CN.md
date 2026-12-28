# Stellaris AI Player 1.9.1 · M5.6-p0-20261228.1

Windows x64 · Stellaris 4.6.2（PE 时间戳 `0x6B12A621`）· 协议 1

单人可以授权模型经营一个独立 AI 帝国。私人联机时，两位玩家各选一个真人帝国，模型经营第三国。本版保留并开放私人联机功能。房主与同伴应使用同一构建，只有房主需要连接模型。本版未进行真实双机实测。

**先用存档副本。** 插件包含 Node.js、运行依赖和 Exchange。另需游戏、[社区启动器 stl](https://github.com/Yidhar/stellaris-launcher/releases) 和 [.NET Framework 4.7.2 或更高版本](https://learn.microsoft.com/en-us/dotnet/framework/install/how-to-determine-which-versions-are-installed)。单人或房主准备 DeepSeek Harness（DSH）或其他支持本地 MCP 和工具调用的客户端。模型请求按客户端设置发送和计费。联机通过 Steam 交换配对、指令、执行结果和诊断记录。

## 安装与启用

1. 已有版本先交还控制，退出游戏，关闭本插件的 MCP 连接和 Exchange，按下文“升级、回退与移除”操作。
2. 新装直接双击 `Stellaris-AI-Player-v1.9.1-Stellaris-4.6.2-Setup.exe`，记下“插件位置”和“已写入插件”构建号。默认在当前用户“文档”下的 `Paradox Interactive\Stellaris\plugins\stellaris-ai-player`。无需管理员权限。使用 `STL_PLUGINS_DIR` 时，应指向已存在的本地插件父目录，安装器、启动器和辅助工具使用相同环境。
3. 也可解压 `Stellaris-AI-Player-v1.9.1-Stellaris-4.6.2-Launcher.zip`，在启动器本地安装入口选择直接含 `stl-plugin.json` 的 `stellaris-ai-player` 文件夹。两种安装方式选一种。启动器更新使用 Launcher 包，需要旧版备份时请走安装器升级。
4. 重新打开社区启动器，允许加载 DLL，选择当前播放集并勾选 **Stellaris AI Player**。从该启动器入局。找不到插件时先检查解压目录层级和播放集。

联机双方核对游戏版本、校验码、插件构建、MOD 和顺序。房主用副本建 Steam 私人大厅，同伴正常加入。双方选不同的真人帝国，各开一个客户端。同伴无需 DSH、模型密钥或手工交换文件。

## 连接 DSH

1. 单人或房主先完成 DSH Desktop 的首次初始化。已有 `stellaris-ai-player` 服务时，核对命令是安装目录中的 `runtime\node.exe`，参数是同一目录下 `mcp-server\dist\index.js` 的完整路径。路径正确直接重连，避免重复登记。个人手动添加的条目由原用户维护。
2. 首次手工接入，在**已安装的插件目录**运行 `Host-DSH.cmd`。按窗口提示在 DSH 的“插件 → 添加插件”中审阅 `logs\DSH-registration` 本地包。运行此命令仅准备或检查登记，之后仍需确认服务已启用。
3. 如选择由插件管理登记，在启动器的插件配置中将 `[mcp]` 下的 `manage_dsh_registration` 设为 `true`。新装默认关闭。单人或房主进入游戏后才会按进程和角色核对登记。菜单和同伴不自动登记。遇到旧路径、手工条目冲突或 `prior_cli_result_unknown` 时，保留原项，先查 `Host-Status.cmd`。若提示 `desktop_must_be_closed`，正常退出 Desktop 后再让插件核对。

**可选技能包**　把单独的 `-DSH-Skill.zip` 解压到 DSH 项目根目录的 `.dsh\skills\`，确认文件位于 `.dsh\skills\stellaris-ai-player\SKILL.md`。使用 Git 时以仓库根目录为准。在此项目新建会话，先请 DSH 加载该技能并说明用途。无需改全局设置。技能不替你登记服务或授权。

## 三段可复制的指令

**1　查询。** 入局后，在启用了服务的 DSH 标准会话中发送。核对构建号、日期、模式与真实名单，联机还要确认双方配对。

> 只用 stellaris-ai-player 的 MCP 查本局构建号、日期、模式、当前授权和可选独立 AI 帝国的名称与编号。联机时也查双方配对。只读，不接管。

**2　授权。** 把“帝国全名”换成唯一名称，重名时先核对首都等可见信息。完整经营含战争、外交等本局可用操作。需要限权时请先写清范围。其他客户端可把 `/goal` 后的内容交给自己的持续任务功能。

> /goal 仅在本局全权接管独立 AI 帝国「帝国全名」，按可见局势自主决策，直到我叫停。联机用双方共同支持的权限。保护真人帝国。跟进原单，结果不明不重发。无事待决时等待相关变化。换局停止。

保持客户端和目标运行。玩家自行决定何时恢复游戏走时。模型由可见局势决定下一步，无事时等待相关事件、条件或原单变化。策略和长期记忆由 DSH 按现有设置管理。插件保留续查所需的游标和操作回执。同局重连先核对目标、权限和原单。换局、读档或身份变化后重新授权。

**3　交还。** 无需等所有业务结束。退出前先发送这段话。

> 立即停止新增操作，保留已付款项目，将当前目标交还原生 AI。核实交还，报告未决订单，结束本目标。联机须确认双方都已交还。

单人查看 `release_readback.confirmed=true`，联机看双方同一步释放。关闭窗口、暂停目标和断线都不能证明已交还。不确定时只查原交还单号，保持停管。详细步骤见同目录 [现场操作单](现场操作单.md)。

**DSH 掉线时交还。** 保持游戏开着，若 DSH 仍在运行先暂停目标。必要时断开这个 MCP 服务，在已安装目录双击 `Host-Control.cmd`。核对本局和 `country_id`。出现提示时，直接回车只查看，输入 `Y` 再回车才交还。看到“已确认交还”才表示成功。该工具支持单人完整接管和联机双方的 `full_strategy`，不调用模型，不接管或改变游戏时间。未确认时按原交还单号续查，联机仍需双方共同确认。

## 排查连接和订单

在安装目录运行 `Host-Status.cmd` 可分别查看三层证据。

- `already_registered`、`registered_live_patch` 和 `existing_entry_reconnect` 等描述登记情况。
- `live_verified=true` 表示近期观察到当前构建的 MCP 初始化心跳及相应 Node 和 DSH 父进程。探测连接和标记为隔离验收的 Goal 不计入 Desktop 连接。
- `game_pipe_open` 和 `game_reply_ms` 表示管道状态与最近实际回复。双开时按 `logs\DSH-role-进程号.json`、`logs\DSH-status-进程号.json` 核对角色和 `game_process_confirmed`。遇到 `pipe_access_denied` 时检查运行时与连接器路径，保留目标和原单，不据此判定游戏退出。

请模型按原单号分别核实受理、入队、实际扣费和完工。结果不明不要重新下单。需要减少重复读取时，可让模型合并相关查询，保留 `view_token`，只取后续变化。缺少候选项时再用 `view=records` 定向补读。无事待决时使用 `wait_for_update` 等待。

## 升级、回退与移除

先交还，退出游戏并关闭本插件连接和 Exchange。另存游戏副本，并按 DSH 提供的方式单独备份所需记忆。安装器只处理插件。已有统一版可双击新版安装器并按提示输入 `U`。也可在其所在文件夹打开 PowerShell，先检查位置和旧版构建，再逐行执行。

```powershell
.\Stellaris-AI-Player-v1.9.1-Stellaris-4.6.2-Setup.exe --check
.\Stellaris-AI-Player-v1.9.1-Stellaris-4.6.2-Setup.exe --upgrade
.\Stellaris-AI-Player-v1.9.1-Stellaris-4.6.2-Setup.exe --check
```

- `--check` 只读核对环境和已安装版本。同构建会逐字节比较发行文件，跳过用户配置和日志。便携启动器可加 `--launcher "启动器目录的绝对路径"` 辅助检测。
- `--upgrade` 备份旧版并保留配置、日志及可迁移的消费游标。记下输出的恢复编号。旧 Host 与 Peer 分包请按原版说明处理。
- 升级后重新核对播放集、服务路径和本局构建。若连接仍指向旧版，在 DSH 重连这一项服务。保留的旧配置可能没有启用新增选项。使用旧版 Exchange 的用户需要重新配对。

在同一 PowerShell 窗口，把上述命令中的 `--check` 换成所需参数。恢复后用对应版本的安装器复查。

| 情况 | 参数及处理 |
| --- | --- |
| 安装中断或提示 `.sap-pending` | `--recover` 核对安装事务。目标缺失且旧版仍在时会放回旧版。新版本已就位时保留旧版备份。之后执行 `--check`。 |
| 查找旧版 | `--list-backups` 列出备份。按构建号找到目标，复制该行的 `--restore` 和完整 32 位编号。 |
| 回退 | `--restore <编号>`，把尖括号和内容一起换成实际编号。优先沿用现有 `config` 与 `logs`，缺失目录由备份补齐。回退后重新检查播放集、连接和授权。 |

**现有目录损坏，恢复时提示 DLL 或版本信息不符**

1. 确认游戏、插件服务、Exchange 和启动器均已退出。若有 `.sap-pending`，先按上表处理安装中断。事务仍无法核实时，保留原目录、事务、备份和报错，停止手工移动。
2. 核对安装器显示的“插件位置”。仅将损坏的 `stellaris-ai-player` 文件夹**整体移到插件目录之外的全新位置另存**，保留其中的配置和记录。不要覆盖已有文件、单独替换 DLL 或移动 `.sap-backup-*`。
3. 原插件位置空出后，用 `--list-backups` 找到可核实的原版备份，再按上表 `--restore`。没有可信备份时，用可信的原版安装器重新安装。使用对应版本安装器 `--check` 核对发行文件，再检查配置和连接。损坏目录中较新的配置、记录不会自动合并，继续保留另存的整份目录。

安装恢复只处理插件文件。恢复存档请用另存的副本，未决操作按原单号查询。

移除前先交还并留存所需记录。如曾同意自动登记，关闭 Desktop，保留同意设置，在已安装目录运行 `Remove-DSH.cmd`，确认托管项已移除。手工登记请自行在 DSH 中移除。最后通过社区启动器卸载插件。

<details>
<summary>进阶参考 · 本机宿主管理、联机回执和旧版 Exchange</summary>

## 本机宿主管理

统一包提供 `ai_player_host_session`。只用于本机主菜单或本地单人游戏。帝国经营授权不含宿主权限。先使用 `op=state` 读取当前 `host_scope`。写操作同时传入该值、`commit=true` 和本次新建的小写 UUID `operation_id`。在 `op=operation` 中查原号。`op=recover` 必须使用原号，只核对及清理本插件自己的暂存，不重发原生命令。未确认的结果保留为 `pending` 或 `outcome_unknown`。超过单页的返回值使用 `op=page`、`part_token` 和前一页 `next_offset` 作为 `offset` 续读，把 `part` 按序拼接再解析 JSON。

也可在安装目录运行 `.\runtime\node.exe .\Host-Session.mjs <命令>`。示例如下。写命令末尾可附小写 UUID。首次执行时省略会生成新编号，结果未知时请用原号查询。

- `state`、`history [offset]`、`operation <UUID>`、`recover <UUID>` 查看当前状态、历史、本单及恢复结果。
- `pause on`、`pause off`、`speed 1` 至 `speed 5` 使用单人时钟。不会绕过游戏对话框或原生锁。
- `saves [战役目录] [offset]`、`save <新存档名>`、`load <战役目录> <文件名>` 与 `return_to_menu` 管理存档。保存只接受新文件，成功须观察到原生提交及同战役下稳定的新文件。读取前先固定源档副本，再交给游戏进行兼容性校验。原件不变。回到同一游戏进程的主菜单后，可用原号恢复命令移除已确认的副本。无法排除退出自动保存时请通过游戏界面自行处理。
- `galaxy` 和 `set_galaxy '<JSON 对象>'` 查看及调整当局银河选项。`start_random`、`start_preset <键> prescripted` 或 `start_preset <键> user` 使用原生开局。`close_start_screen [开局 UUID]` 仅关闭当前介绍页。
- `presets [offset] [limit]`、`preset <键> [来源]` 查看已载入预设。`preset_export <键> prescripted` 和 `preset_export <键> user` 优先从原生虚拟文件系统读取唯一匹配原文，无法证明开局以来文件未变。`game` 来源仅查游戏基础文件。MCP 接口导入直接接收 `text` 字符串，不能指定主机文本路径。
- `preset_import <文本文件路径>` 导入单个预设。`preset_clone <原键> <JSON 文件路径>` 使用包含 `source`、新 `key` 和可选 `changes` 的对象克隆。原生校验通过后才发布隔离文件，原始游戏、MOD 和正式自建预设不变。
- `preset_library [offset]`、`preset_export <隔离文件名>` 返回文件、键、修订及原文。`preset_edit <隔离文件名> <文本路径> isolated:<修订>` 替换完整文本。`preset_change <隔离文件名> <JSON 文件路径> isolated:<修订>` 可分别调整国名、物种、政体、起源、思潮、公民性或统治者，未修改的 MOD 字段保留。编辑结果另存为新修订。
- `start_preset <隔离文件名> isolated:<修订>` 固定本次开局副本，原生结果不明时保留。`preset_delete <隔离文件名> confirm:<修订>` 仅删除对应隔离修订。MCP 直接传 `file` 和 `revision`。删除中断后按原号恢复，身份不匹配时保留现场。

## 双端断线与交还

自动路径使用当前 Steam 双人大厅。热加入后若玩家已退出大厅，插件可使用游戏内已连接的 Steam 服务器与客户端交换配对回声和订单记录。只接受当前双人局的对端，连接本身不会选择或接管第三国。失联后停止新增指令。原生执行、授权、控制交还、双端共享尾步、Peer 记录回传及落盘报告分别核对。`control_released` 只说明释放状态。`numbered_delivery.sealed_delivery` 只覆盖该版本的 Steam 编号投影，仍需另查游戏效果和同步情况。发现 `-incomplete.json`、`diagnostic_rows_omitted` 或任一端资料缺失时保留原记录。

另行配对的旧 Exchange 路径使用 `3-Pair.cmd`、`3a-Ticket.cmd` 和 `4-Run.cmd`。辅助进程按实际游戏 PID、启动时间及完整轮次识别写入归属。同一游戏可按原配对续传。游戏退出或身份无法核对时，仅可按已有编号补传历史资料，不能恢复游戏控制。轮次冲突时保留现场并使用新配对。请勿向同伴发送日志、存档、个人配置或私有配对目录。

</details>
