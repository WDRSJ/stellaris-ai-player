# Stellaris AI Player 1.9.1 · MCP 快速接入

适用于 Windows x64 和 Stellaris 4.6.2。单人由自己连接模型。本版保留并开放私人联机功能。房主与同伴应使用同一构建，只有房主需要连接模型。本版未进行真实双机实测。

## 让游戏加载插件

1. 退出游戏。双击 `Setup.exe` 安装，或在社区启动器里导入 `Launcher.zip` 解压后直接含 `stl-plugin.json` 的文件夹。任选一种。
2. 在社区启动器允许加载 DLL，在本次播放集勾选 **Stellaris AI Player**，从该启动器启动游戏。首次建议用存档副本。
3. 找到安装器显示的插件位置。默认在“文档”下的 `Paradox Interactive\Stellaris\plugins\stellaris-ai-player`。以下只选一种接入方式。

## 使用 DeepSeek Harness（DSH）

1. 完成 DSH Desktop 初始设置，选择支持工具调用的模型。已有 `stellaris-ai-player` 服务时，核对下方路径并重连，跳过重复登记。
2. 在已安装的插件目录双击 `Host-DSH.cmd`，按提示在 DSH 选择“插件 → 添加插件”，导入该目录下的 `logs\DSH-registration` 并启用服务。脚本只准备登记文件。若服务没有出现，可重启 DSH。
3. 也可用自动登记代替第 2 步。在启动器的插件设置里把 `[mcp]` 下的 `manage_dsh_registration` 改为 `true`，再进入单人或房主战局。默认关闭。

**可选的 DSH 技能包**　将文件名以 `-DSH-Skill.zip` 结尾的独立包解压到当前 DSH 项目根目录的 `.dsh\skills\`，确认文件位置为 `.dsh\skills\stellaris-ai-player\SKILL.md`。如果使用 Git，放在仓库根目录下。从此项目新开会话，先说“请加载 stellaris-ai-player 技能，只说明它能做什么”。技能不需要改全局设置，也不会登记 MCP 或授予控制权。未启用项目技能时，仍可直接使用下文提示词。

## 使用其他 MCP 客户端

添加名为 `stellaris-ai-player` 的本地 **stdio** 服务。命令填插件内 `runtime\node.exe` 的完整路径，唯一参数填同一目录下 `mcp-server\dist\index.js` 的完整路径。客户端负责启动服务。无需另装 Node.js 或开放端口。

支持 `mcpServers` 的客户端可合并下列条目。把两处路径换成本机安装位置，保留其他服务。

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

## 进局后依次发送

**先查询。** 联机双方各选不同的真人帝国。进入战局后，在已启用工具的新会话里发送这段话。

> 只用 stellaris-ai-player 的 MCP 查本局构建号、日期、模式、当前授权和可选独立 AI 帝国的名称与编号。联机时也查双方配对。只读，不接管。

核对日期、模式和帝国名单。1.9.1 的构建号是 `M5.6-p0-20261228.1`。只见工具名时，重连这一项 MCP 再查。DSH 用户可双击 `Host-Status.cmd` 检查 `game_pipe_open` 和 `game_process_confirmed`。仍需收到本局回复才能确认连接。

**再授权。** 将“帝国全名”换成名单中的唯一目标，重名时先核对首都等信息。下面授予全部可用经营权，含外交和战争。需要限权时请在授权前明确范围。使用其他客户端时，把 `/goal` 后的内容交给它的持续任务功能。

> /goal 仅在本局全权接管独立 AI 帝国「帝国全名」，按可见局势自主决策，直到我叫停。联机用双方共同支持的权限。保护真人帝国。跟进原单，结果不明不重发。无事待决时等待相关变化。换局停止。

DSH 负责决策和按现有设置保存记忆。插件提供实时信息、执行回执和等待条件。保持客户端和目标运行，游戏暂停时自行决定何时恢复走时。同局断线先核对身份、权限和原单。换局、读档或身份改变后须重新授权。模型用量按所选服务计费。

**最后交还。** 不用等订单完成。退出前发送这段话。

> 立即停止新增操作，保留已付款项目，将当前目标交还原生 AI。核实交还，报告未决订单，结束本目标。联机须确认双方都已交还。

等待确认再退出。单人要看到控制已回到原生 AI，联机须在同一步确认双方均释放。暂停目标、关闭对话或失联都不能证明交还。结果不明时只按原交还单号核查，保持停管。升级和回退见插件内 `README.zh-CN.md`。

**DSH 掉线时交还。** 保持游戏开着，若 DSH 仍在运行先暂停目标。必要时断开这个 MCP 服务，在已安装目录双击 `Host-Control.cmd`。核对本局和 `country_id`。出现提示时，直接回车只查看，输入 `Y` 再回车才交还。看到“已确认交还”才表示成功。该工具支持单人完整接管和联机双方的 `full_strategy`，不调用模型，不接管或改变游戏时间。未确认时按原交还单号续查，联机仍需双方共同确认。

## 长局与压缩

模型可用 `execute_batch` 合并读取。先用 `view=decision` 取摘要，遇到客户端截断时用 `view=records` 按页读取。保留返回的游标和原单号。看到 `mixed_dates` 时，提交前只刷新受影响的目标及费用。没有变化时用 `wait_for_update`。压缩后先核对世界、授权与原单，避免重发。插件不会直接改变 Token Saver 设置或替你调用模型。

在已绑定的帝国内，向 `ai_player_get_status` 的 `inspect` 传入 `[{"method":"get_research","params":{"area":"physics"},"menu":"compact","content":{"limit":3}}]`，一次取到精简选项和匹配到的游戏定义。模组说明只作参考，实际可用性和费用以当前游戏为准。看到 `next_inspect` 就用它续读。

收到联合宣战邀请时，让模型查看 `get_diplomacy` 的 `war_invitations`，按同一票号选择接受或拒绝。自己的答复、预估阵营和实际参战国可分别查询。

查补员或改组时，将原单中的 `factory_ship_ids` 或已记录的船号作为 `get_fleets` 的 `ship_ids`。用 `membership_verified` 核对当前归属。暂时查不到的船可能已转移，先查原单和实际编队。联合宣战按原单看投票，用 `get_wars` 看当前已知参战国。没看到对方参战不能推断对方拒绝。巨像派遣要另查目标变化。

事件中的 `dialog_only` 表示追问。用同一事件的新凭据查回复和后续选项。长期订单可与其他行动并行，按原单号和当前局势判断进展。

舰队汇总按需展开 `detail=true`。用 `role=templates` 查询空编队及现有模板。新建后按 `created_template_id` 查，不依赖显示名。改变某组默认偏好与给一支舰队下达任务是两个操作。要撤销其中一条，使用该行返回的 `cancel_arguments`，不要清空其他命令。

## 更换版本或移除

交还后退出游戏，关闭插件连接及 Exchange。把需要的 DSH 记忆按客户端提供的方式单独备份。插件备份覆盖配置和操作记录，长期策略与记忆由 DSH 管理。已有统一版可双击新版安装器输入 `U`，保存恢复编号。回退用 `--list-backups` 找到目标，再按其输出运行 `--restore`。恢复后重连并查本局。移除时先在 DSH 删除手工登记，自动登记用户关闭 Desktop 后在插件目录运行 `Remove-DSH.cmd`，再通过社区启动器卸载插件。
