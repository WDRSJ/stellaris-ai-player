# 维护与社区接手

**欢迎社区在许可证范围内继续维护或分叉。未承诺未来游戏版本适配。**

当前版本为 1.9.0。对照 GitHub 上同版本的标签、源码包和验收记录确认发行内容。仓库保持开放。请保留作者说明、特别鸣谢、[MIT](LICENSE)、[第三方署名](THIRD-PARTY-LICENSES/NOTICE.md)和历史版本。

## 从干净源码开始

在同一仓库检查 `git status`、[版本与构建号](version.json) 和 [AGENTS.md](AGENTS.md)。源码包可直接解压构建，不需要旧安装或私人开发目录。GitHub Desktop 和 Codex 应打开同一工作树。需要同步上游时，`Update` 仅在干净的 main 上快进，其余情形仅获取远端变化。分叉仓库自行核对 origin。

准备 Windows x64、VS 2022 的桌面 C++ 与 CMake、.NET Framework 4.7.2+、PowerShell 7.3+、Python 3.12+、Node.js 22 x64 和 npm。打包 PDF 要有 Chrome 或 Edge，可设置 `CHROME_BIN`。在根目录运行以下命令，通常只需第一条。

```powershell
pwsh -NoProfile -File ./maintain.ps1 Package
pwsh -NoProfile -File ./maintain.ps1 Check -KeepBuild
pwsh -NoProfile -File ./maintain.ps1 Clean -Preview
```

- `Package` 按锁文件恢复开发依赖，编译 x64 Release DLL、TypeScript 和 Exchange，执行回归与打包验收。默认从 Node 官网取得可分发运行时。也可用 `-NodeRoot` 或 `STELLARIS_AI_NODE_ROOT` 指向含原版 node.exe 和完整 LICENSE 的独立 Windows x64 目录。
- `Package -VerifySource` 另解压本轮 Source.zip 到仓库外，重新装依赖、编译、回归和生成安装包，逐文件核对再次导出的源码。只有这一轮成功才把 `D1.source` 标为通过。
- `Package -SessionTrace <本地 JSONL> -LiveSession <单人会话 ID>` 可另核对隔离局回执。客户端将每次真实调用按顺序记录为 `{"tool":"工具名","arguments":{},"reply":{}}`，`reply` 使用解析后的 `structuredContent`。只将去标识摘要放进报告，原始记录留在本机。`A1.live` 校验提供的回执，不证明日志来源，也不代表 `A1.dsh` 自然语言实测。不要把夹具、不同构建或不同会话的证据混用。
- `Check` 仅构建和回归。`-KeepBuild` 保留中间文件。命令默认会清理构建依赖，请勿与其他构建同时运行。`Clean` 去掉 `-Preview` 清生成物，再加 `-Artifacts` 会清本地成品，不清正式插件、存档或 `.local`。
- 在 `artifacts/<版本目录>/` 核对 `*-Setup.exe`、`*-Launcher.zip`、`*-Source.zip`、`*-DSH-Skill.zip`、中英文 PDF、MCP 快速接入、`*-Acceptance.json` 和 `SHA256SUMS.txt`。用 `Get-FileHash -Algorithm SHA256 -LiteralPath <文件路径>` 比对同一构建，路径换成实际值。若缺项或状态不完整，先查失败步骤，不能拿历史成品补齐。
- [验收清单](maintenance/acceptance.json) 给出入口、预期与样本，[回归清单](maintenance/tests.json) 登记测试。[1.7.0 基线](maintenance/baseline-170.json) 用于比较 compact 与 full 的接口、字节、调用次数、延迟和内存。固定运行时与夹具，在相同请求序列上比较，单次离线延迟不能推出游戏帧率。新用例要能复现失败，区分通过、失败、未运行和不适用。

## 从请求追到实际效果

|入口|检查点|
|---|---|
|[工具注册](mcp-server/src/tools.ts) · [动作发现](mcp-server/src/player-tools.ts) · [动作表](docs/actions/README.md)|用 `ai_player_get_status` 的 `discover` 查询当前方法与动作。紧凑模式走分组及 op，完整模式直接调用。先取得会话、当前目标、可见候选与费用，再按返回的 schema 请求。|
|[协议](mcp-server/protocol.json) · [原生入口](bridge/src/dll_main.cpp) · [授权](bridge/include/core/authority.hpp)|协议 1，UTF-8、LF 分帧。保留 request_id、session_id、player_id，不能把请求编号当订单编号。单人在 observe_empire 后绑定目标。完整授权用 full_control 与 full_strategy，核实实际生效。宿主存读档、时钟和开局另需授权。|
|[双端握手](bridge/include/core/paired_wire.hpp) · [联机控制](bridge/include/core/p0_control.hpp) · [动作位图](bridge/include/core/p0_action_profiles.hpp) · [MCP 校验](mcp-server/src/p0.ts)|两名真人 A、B 各自选国，房主选独立 AI 国 C。核对构建、Steam 发送者、名单、角色、世界、会话代次和共同能力。房主确认 `confirmed_roster={a,b,c}` 后按范围申请 Hold，双端同一步生效后才接受共同获准的命令。新增动作检查旧位序、容量与未知值拒绝。|
|[实时归属](bridge/include/domains/fleet_locations.hpp) · [联合参战](bridge/src/domains/war_actions.cpp) · [事件归档](bridge/src/domains/astral_choice.inc)|检查原始标识、来源和采样日期。将未定位对象保留为未知。联机以双方共同回执确认，单端事件不能结算联机原单。|
|[原单](bridge/include/core/operations.hpp) · [效果](bridge/src/core/p0_effects.cpp) · [批次](mcp-server/src/order-book.ts)|每笔写入使用独立 operation_id。受理、入列、扣款、完工和后续效果分别核验。按原 operation_id 查 get_control_state，长回执按 next_receipt 续查。不得仅靠队列消失推断完工。|
|[玩家设置](bridge/include/domains/empire_settings.hpp) · [限行](bridge/include/domains/system_restrictions.hpp) · [上游审计](docs/upstream/README.md)|4.6.2 的按域科研开关、母港、限行和己方标本读数有可见性、用途及身份限制。null 保持未知。新增写入要有当前版目标、资格、报价、原生命令和回读依据，不能由 SDK 名称推断。|

**错误与恢复**　`invalid_request` 先查参数，身份改变或 `session_changed` 停止新增指令并重核授权。原生拒绝按 reason 刷新对象。`operation_pending`、`outcome_unknown`、超时和断线只续查原单。去重回执不代表发生第二次扣款。联机名单、版本、授权或同步证据丢失时保持停管，恢复前再次核对双方。不能从文件或历史日志恢复写权。

**数据边界**　插件没有长期治理数据库或固定决策周期。DSH 管理策略与记忆。持久化启用时，`batches.jsonl` 在发送前记录 actor（会话、玩家、国家、代次及可选世界）、batch_id、operation_id、method、intent 与依赖等。明确未提交可追加 not_submitted，只有引擎回执能证明已执行。文件会按大小或记录数轮换。升级保留配置、日志和可迁移消费游标。若改变格式，应验证旧记录、缺字段、截断、重复、跨局隔离和回退，不要将原始存档或授权材料纳入测试。

## 安装、故障与实机边界

1. 从干净源码包重跑 Package，验证无 Git 和已安装插件也能构建。升级演练在隔离目录用本机 stl 执行 `pwsh -File ./maintain.ps1 Package -Isolated -Previous <旧版Launcher.zip>`。分别用可取得的 1.6.1、1.7.0 与 1.8.0 包，核对升级、恢复、配置与日志，缺少旧包则标记未运行。
2. 先用存档副本，保持原有 DLC 和 MOD 顺序。核对当前构建、游戏日期、名单和配对。旧档、重载、切换帝国或真人接管后必须重新确认授权。连接指向旧版时执行 Host-Status.cmd 并仅重连本插件。DSH 的登记、技能和模型设置见[快速上手](docs/MCP-Quickstart.md)。
3. 交还先停止新增指令，保留已付订单。单人查 `release_readback.confirmed`，联机查双方同一步释放及 Hold 清除。DSH 离线时暂停目标，必要时断开服务。保持原局，由单人或房主运行 [Host-Control.cmd](m56/unified/Host-Control.cmd)，默认只读，核对编号后输入 Y 交还可验证的完整接管。未确认继续查原单。退出后按[安装器恢复说明](m56/unified/README.zh-CN.md)使用 `--recover` 或指定备份 `--restore`。存档和 DSH 记忆另行备份。
4. 有条件做单人实机核对时，在隔离副本中依次检查接管、科研或建设、跨月、原单效果、重连和交还，另记真实 DSH 自然语言调用。已加载测试副本才用 `pwsh -File ./maintain.ps1 Live` 做只读检查。将实际游戏年数、构建和未覆盖行为写入报告。不能把流程说明当结果。

**按维护者决定，本版未进行双机实机验收**。保留私人联机正常入口、离线正反例和双端协议检验。区分源码、离线、同机双端、历史回放、单人实机及真实 DSH。历史双机材料不证明本版已实测。

## 下一次游戏更新和版本交接

1. 游戏更新前执行 `pwsh -File ./maintain.ps1 Snapshot`，更新后执行 `pwsh -File ./maintain.ps1 Compare`。按 [COMPAT](maintenance/COMPAT.md) 比对 PE、SDK、命令工厂、内容和版本。首先检查 [SDK](bridge/include/sdk/stellaris_sdk.hpp)、[映像门禁](bridge/include/core/game_profile.hpp)、[协议兼容](bridge/include/core/peer_compatibility.hpp) 和 [插件清单](plugin/stl-plugin.template.json)。字段、调用约定、资格和价格需逐项核实，不能只换时间戳。
2. 先复查受影响的可见性、收费、拒绝路径和原单回读，再跑 Check 与 Package。若改变原生写入或同步，补充身份变化、消息重复与乱序、断线、重入、双方同一步交还等用例。仅共享脱敏复现，私人日志、存档、密钥、游戏资源和本机快照留在本地。
3. 新维护者准备新版本时更新 [双语变更](maintenance/changes.json)，区分上个发布版 base 与本地验收基线。执行 `pwsh -File ./maintain.ps1 Version -Version x.y.z`，换游戏目标才加 `-Game x.y.z`。可用 `-BuildId` 指定构建。核对受管字段及 README 后重新打包。
4. [Windows CI](.github/workflows/release.yml) 的构建与草稿作业分离。PR 只构建。已有 main 推送或经明确选择的手工流程可能触发草稿，请在操作前核实权限。未来如另获发布授权，先核对提交、版本、验收、哈希、许可、草稿目标及附件，已存在的标签与发行记录不覆盖。本地构建无须发布凭据。

## 历史实测记录

以下为对应旧版记录，仅供回归定位。

1.5.52 的单人隔离档已验证直接 MCP 读档及观察续读。此前 DSH 真实经营、跨月、事件、交还，另有无底稿造舰、改件和补员中移动的单人场景。新原生变更需重新做受影响的实机检查。玩家全部操作等价性与 MOD 变体覆盖尚未证实。

1.5.55 在 4.6.2 原版双机 Steam 热加入后完成完整接管、忙槽科研替换、建设实扣与完工、市场交易、双向外交、设计造舰、移动和补员归队、跨月经营及 DSH 连接器重启续办。自然语言交还后双方同一步解除控制，两笔在建项目按原单完工，原生 AI 新启用法令。期间一次 Steam 通信中断后继续执行，未观察到 OOS。用 m56/current/paired_report.py 核验编号封存记录，游戏效果另查原单和存档。

1.5.56 在 4.6.2 原版双机读取同一测试战局后，首笔造舰双方同队列且各记录一次实扣，船已交付。客机退回主菜单再加入，房主仍为同一次载入。DSH 核对原单并重新取得完整授权，完成舰队合并、科研、传统、区划与造舰。交还时双方同一步清零，另一在建区划随后双端确认完工，存档显示原生 AI 更新了资源目标。重进后的交还记录完整，未观察到新失步。重进前的城市区划由 6 增至 7，但原单仍显示已受理。

1.5.57 在 4.6.2 原版双机复验通过。客机在城市区划施工中退回菜单再加入，DSH 重新接管，双方跟踪同一队列项至区划由 7 增至 8，原单确认完工，500 矿物仅扣一次。重进后舰队改装双端执行并确认完成。双方在 8021101 步同步交还，原生 AI 新增建设，双端记录已封存，未观察到失步。若离线期间队列项已消失，不能单凭消失判作完工。换档不恢复旧授权。其他在途业务跨重进、补员归队配额、多人事件和战斗仍需对应实机证据。

1.6.0 增加升级后的旧 MCP 自动重连。若 DSH 报名单无法核实，先核对房主游戏和 DSH 服务实际加载的构建，再检查 Steam 配对。不要重发已受理订单。
