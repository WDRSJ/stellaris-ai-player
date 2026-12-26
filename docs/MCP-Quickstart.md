# Stellaris AI Player 1.7.0 · 第一次连接 MCP

适用于 Windows x64 与 Stellaris 4.6.2。单人由自己连接模型，多人只在房主电脑上连接。朋友安装并启用同版插件即可。双方各开一个游戏客户端。

## 先让游戏加载插件

1. 双击 Setup.exe 安装。也可以解压 Launcher.zip，在社区启动器中安装直接包含 stl-plugin.json 的 stellaris-ai-player 文件夹。两种方式选一种。
2. 在社区启动器里启用 DLL 加载，并在当前播放集中勾选 Stellaris AI Player。用该启动器启动游戏。
3. 找到安装器显示的插件位置。默认在「文档 → Paradox Interactive → Stellaris → plugins → stellaris-ai-player」。看见 Host-DSH.cmd、runtime 和 mcp-server 就找对了。下面选择一种连接方式。

## 使用 DeepSeek Harness（DSH）

1. 先打开 DSH Desktop，完成首次设置，确认所选模型能正常对话且支持调用工具。如果已经有 stellaris-ai-player 服务，核对路径并重连，直接跳到验证步骤。
2. 在已安装的插件目录双击 Host-DSH.cmd。根据窗口提示，在 DSH 的「插件 → 添加插件」里选择该目录下的 logs\DSH-registration 文件夹，确认添加并启用。如未显示服务，重新打开 DSH。
3. 想让插件代为登记时，可用这个方法代替第 2 步。在社区启动器的插件设置中把 [mcp] 下的 manage_dsh_registration 设为 true，随后进入单人或房主战局。新装默认关闭自动登记。不要再手动添加第二份。

## 使用其他支持本地 MCP 的客户端

选择「添加本地服务器」，传输方式选 stdio。名称填 stellaris-ai-player。命令选择插件内 runtime\node.exe，参数只填一项，即同一插件内 mcp-server\dist\index.js 的完整路径。两个路径都指向安装位置。由客户端启动该服务，无需另外安装 Node.js、填写网址或开放端口。

如果客户端采用 mcpServers 格式，可将下列条目合并到已有配置。把两处路径换成实际安装路径，保留其他服务。若客户端分栏填写，请去掉 JSON 的双引号和方括号。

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

## 先验证，再接管

进入战局，多人等双方选好不同真人帝国。新建标准会话，启用该服务，先发这段话。

> 只用 stellaris-ai-player 的 MCP 查询本局构建号、游戏日期、单人或联机模式和可选独立 AI 帝国名称。只读，不接管。

看到与游戏一致的日期和真实帝国名单，才说明已连到游戏。1.7.0 的构建号是 M5.6-p0-20261226.3。若只看到工具名，请确认已经进局、插件已加载、路径正确。DSH 用户还可双击 Host-Status.cmd，查看 game_pipe_open 和 game_process_confirmed。其他客户端直接核对游戏回复。

把「帝国全名」换成名单中的唯一名称。DSH 可直接发送下列目标，其他客户端请用自身的持续任务功能。普通单次对话不会自动保证持续运行。

> /目标 仅在本局完整接管独立 AI 帝国「帝国全名」，使用本局支持的全部正常玩家操作自主经营，直到我叫停。保护真人帝国。联机时使用双方共同支持的完整权限。根据局势自主决策，跟进原单，结果不明时不要重发。

暂停时命令可能要等游戏恢复走时才能执行。要结束时直接发下文，等待交还确认后再退出。

> 现在停止新增订单，保留已付款项目，把当前目标帝国交还原生 AI，核实交还成功后结束目标。联机时确认双方均已交还。

仅暂停目标或关闭聊天不会完成交还。若升级后名单仍无法读取，先重连这一项 MCP 服务，再重新查询本局。安装和回退详见插件内 README.zh-CN.md。

## 持续经营时减少模型调用

已经下达经营目标后，可以补发下面这段话。它只改变查询和跟单方式，不替模型制定策略，也不改变授权范围。

> 把同一轮决策所需的读取合并到 execute_batch，按需选择字段。需要效果说明时通过 content 查本局游戏和 MOD 定义，保留视图令牌只取后续变化。无事待决时等事件或原单变化。结果不明只查原单，不重复下单。不要为了找一个字段反复展开大回包或读取临时文件。

使用 Token Saver 时，长列表或批量查询可传 `view=records`。每行依次给出字段路径、值和可选的数组起点。压缩后信息够用就直接决策。缺少证据时，用 `refresh_view` 加 `read_index` 只补取缺失项。实际消费以模型服务商账单为准。

首次批读传 `track=true`，保留每页的 `view_token`。下一页直接用 `next_batch`，下次取变化用 `since_view`。查原单按 `next_receipt` 续读。重连后令牌失效时先核对战局和帝国，再按原条件或原单号重查。
