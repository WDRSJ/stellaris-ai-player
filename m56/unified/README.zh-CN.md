# Stellaris AI Player 1.7.0 · M5.6-p0-20261226.3

适用 Windows x64、Stellaris 4.6.2（PE 时间戳 `0x6B12A621`）、[社区启动器 stl 0.1.15](https://github.com/Yidhar/stellaris-launcher/releases/tag/v0.1.15) 和协议 1。单人、房主和同伴共用一套安装包。安装器内含插件、Node.js、运行依赖和 Exchange，另需 [.NET Framework 4.7.2 或更高版本](https://learn.microsoft.com/en-us/dotnet/framework/install/how-to-determine-which-versions-are-installed)。游戏和社区启动器需自行准备，只有使用模型的一方需要 DSH Desktop。请先在隔离副本和复制的存档上验证。

## 在 Windows 安装和启用

1. 如已在使用插件，先停止任务并核对交还回执。退出 Stellaris，关闭使用该插件的 DSH 连接和 Exchange。安装器不会代为关闭进程。
2. **首次安装**直接双击 `Stellaris-AI-Player-v1.7.0-Stellaris-4.6.2-Setup.exe`，记下窗口中的“插件位置”和“已写入插件”构建号。默认位置在当前用户的“文档”下，子目录是 `Paradox Interactive\Stellaris\plugins\stellaris-ai-player`。安装器无需管理员权限，不修改启动器或 DSH 设置。若启动器已有 `STL_PLUGINS_DIR`，在相同环境中运行安装器、Host 和 Exchange。该变量应指向已存在的本地插件父目录。
3. 重新打开社区启动器，选择本次使用的播放集，在插件列表中启用 **Stellaris AI Player**（构建号见插件简介），并确认启动器设置中允许加载 DLL 插件。由该启动器启动游戏。找不到插件时，先核对“插件位置”下是否直接含 `stl-plugin.json`，再核对[启动器的插件目录和播放集](https://github.com/Yidhar/stellaris-launcher/blob/v0.1.15/docs/PLUGINS.md)。
4. 也可以仅使用 `Stellaris-AI-Player-v1.7.0-Stellaris-4.6.2-Launcher.zip`，解压后在启动器的本地安装入口选择直接含 `stl-plugin.json` 的 `stellaris-ai-player` 文件夹，再按上一步启用。两种方式选一种即可。已有统一版要保留旧版备份时，使用下方的安装器升级流程。

多人游戏通过 Steam 在房主与客机之间交换配对信息、指令、执行结果和诊断记录。DSH 通过本地 MCP 读取游戏信息，并按所选模型服务的设置发送请求。启动器可从[项目主页](https://github.com/WDRSJ/stellaris-ai-player)检查最新公开发行版，自动更新只匹配 Launcher 压缩包。

## 从旧版统一包升级

已安装统一版时，先用下方 `--check` 确认实际构建。历史版本举例包括 1.5.38（`M5.6-p0-20261217.16`）、1.5.39（`M5.6-p0-20261217.17`）、1.5.40（`M5.6-p0-20261220.1`）、1.5.41（`M5.6-p0-20261220.2`）、1.5.42（`M5.6-p0-20261220.3`）、1.5.43（`M5.6-p0-20261221.1`）和 1.5.44（`M5.6-p0-20261221.2`）。先按上文关闭游戏与辅助进程。在安装器所在文件夹打开 PowerShell，逐行执行，先确认显示的是预期的旧插件位置和版本。

```powershell
.\Stellaris-AI-Player-v1.7.0-Stellaris-4.6.2-Setup.exe --check
.\Stellaris-AI-Player-v1.7.0-Stellaris-4.6.2-Setup.exe --upgrade
.\Stellaris-AI-Player-v1.7.0-Stellaris-4.6.2-Setup.exe --check
```

- `--check` 只读检查安装位置、运行环境、启动器候选目录和已安装构建。同构建会逐字节比较发行文件，跳过用户配置、日志和存档。便携启动器可加 `--launcher "启动器目录的绝对路径"`，该选项只帮助检测启动器。文件一致仍需进入游戏核对实际加载和连接。
- `--upgrade` 在暂存目录中准备新版本，保留现有 `config`、`logs` 及可迁移的消费游标，再将旧目录完整备份。记下输出的 `--restore` 编号。双击安装器遇到已有统一版时也可输入 `U` 确认升级。旧 Host 和 Peer 分包按原版说明处理。
- 升级后重新核对播放集。若旧版 MCP 仍在后台，单人或房主入局后会核对 DSH 父进程、插件路径和游戏连接，只结束本插件已断开游戏的旧版服务，由 DSH 自动重连。若名单仍无法读取，在 DSH 里重连本插件即可。保留旧配置意味着新选项可能仍未启用。双方联机需使用同一构建。旧 Exchange 配对启动文件保留在备份里，继续使用 Exchange 时重新配对。

## 接入 DSH 和确认连接

1. 单人或房主先完成 DSH Desktop 的首次初始化。已有 `stellaris-ai-player` 服务时，核对命令是安装目录中的 `runtime\node.exe`，参数是同一目录下 `mcp-server\dist\index.js` 的完整路径。路径正确直接重连，避免重复登记。个人手动添加的条目由原用户维护。
2. 首次手工接入，在**已安装的插件目录**运行 `Host-DSH.cmd`。按窗口提示在 DSH 的“插件 → 添加插件”中审阅 `logs\DSH-registration` 本地包。运行此命令仅准备或检查登记，之后仍需确认服务已启用。
3. 如选择由插件管理登记，在启动器的插件配置中将 `[mcp]` 下的 `manage_dsh_registration` 设为 `true`。新装默认关闭。单人或房主进入游戏后才会按进程和角色核对登记。菜单和同伴不自动登记。遇到旧路径、手工条目冲突或 `prior_cli_result_unknown` 时，保留原项，先查 `Host-Status.cmd`。若提示 `desktop_must_be_closed`，正常退出 Desktop 后再让插件核对。
4. 进入复制的测试局，用 DSH 标准模式新建会话，请它“只读查询当前构建、模式、游戏日期、授权状态和可见的独立 AI 名单，先不要接管”。确认构建号与本包一致后再按同包《现场操作单.md》选定目标。结束时要求交还原生 AI 并核对释放回执。暂停、断连或目标结束不会撤销已付款的游戏指令。换局后重新核对授权。

在安装目录运行 `Host-Status.cmd` 可分别查看三层证据。

- `already_registered`、`registered_live_patch` 和 `existing_entry_reconnect` 等描述登记情况。
- `live_verified=true` 表示近期观察到当前构建的 MCP 初始化心跳及相应 Node 和 DSH 父进程。探测连接和标记为隔离验收的 Goal 不计入 Desktop 连接。
- `game_pipe_open` 和 `game_reply_ms` 表示管道状态与最近实际回复。双开时按 `logs\DSH-role-进程号.json`、`logs\DSH-status-进程号.json` 核对角色和 `game_process_confirmed`。遇到 `pipe_access_denied` 时检查运行时与连接器路径，保留目标和原单，不据此判定游戏退出。

## 减少长局的重复读取

可以告诉模型「先用 execute_batch 合并相关查询，优先用 view=decision，只在缺少判断依据时展开详情。没有待办就用 wait_for_update 等相关变化。付费订单保留原单号，结果不明先续查。」要了解候选对象的效果，可请求 include_content。使用 Token Saver 等会压缩长行的客户端时，可把 view 改为 records。两种方式都不需要修改客户端全局设置。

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

## 安装中断、回退和移除

关闭游戏和插件辅助进程，在安装器所在文件夹使用 PowerShell。按实际情况选择命令。

| 情况 | 操作 |
| --- | --- |
| 安装中断或发现 `.sap-pending` | 运行 `.\Stellaris-AI-Player-v1.7.0-Stellaris-4.6.2-Setup.exe --recover`。目标缺失且上个版本仍在时会将其放回。新版本已就位时会核对并保留旧版备份。之后执行 `--check`，首次安装仍缺插件时再运行安装器。 |
| 查找旧版本 | 运行 `.\Stellaris-AI-Player-v1.7.0-Stellaris-4.6.2-Setup.exe --list-backups`，按构建号找到所需版本，复制该行的 `--restore` 和完整 32 位编号。 |
| 恢复指定备份 | 运行 `.\Stellaris-AI-Player-v1.7.0-Stellaris-4.6.2-Setup.exe --restore <编号>`，将 `<编号>` 连同尖括号替换为实际编号。优先沿用当前 `config` 和 `logs`，缺失的目录由备份补齐。恢复后重新核对构建、播放集及 DSH 连接。 |

**现有目录损坏，恢复时提示 DLL 或版本信息不符**

1. 确认游戏、插件服务、Exchange 和启动器均已退出。若有 `.sap-pending`，先按上表处理安装中断。事务仍无法核实时，保留原目录、事务、备份和报错，停止手工移动。
2. 核对安装器显示的“插件位置”。仅将损坏的 `stellaris-ai-player` 文件夹**整体移到插件目录之外的全新位置另存**，保留其中的配置和记录。不要覆盖已有文件、单独替换 DLL 或移动 `.sap-backup-*`。
3. 原插件位置空出后，用 `--list-backups` 找到可核实的原版备份，再按上表 `--restore`。没有可信备份时，用可信的原版安装器重新安装。使用对应版本安装器 `--check` 核对发行文件，再检查配置和连接。损坏目录中较新的配置、记录不会自动合并，继续保留另存的整份目录。

安装恢复只处理插件文件。游戏存档和原单恢复见上文。

移除前先交还并留存所需记录。如曾同意自动登记，关闭 Desktop，保留同意设置，在已安装目录运行 `Remove-DSH.cmd`，确认托管项已移除。手工登记请自行在 DSH 中移除。最后通过社区启动器卸载插件。
