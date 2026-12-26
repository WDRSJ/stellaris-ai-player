# 玩家动作对照

[逐项表](ogas.json)以 OGAS [公开说明](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/docs/releases/v0.6.0.md)和 [动作描述](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py)为索引。2026-12-26 固定，详见[版本与许可](../upstream/README.md)。仅记录行为、公开标识和本项目独立核验结果。未运行 OGAS，未见其私有运行库。

|来源|有对应请求路径|分步组合|当前无等价写入|
|---|---:|---:|---:|
|公开清单|140|1|19|
|额外注册描述|30|2|46|

此处的路径仅说明本地代码可表达相应请求。一次外交行动可能涉及多种草案，多个上游名称也可能使用同一命令。这些数字不能换算成实测成功次数或工具数量。

## 使用与证据

1. 在表中搜索标识或任务。点击标识查看固定版本对应定义。每个分组共用同一段对象、读取、候选、报价、回读与本地文件说明。带 † 的只在额外注册描述中找到。源文件对 replace_building 另有显式排除，未计入该集合，本地仍可通过 queue_construction 的对应变体处理。
2. `authorized_ai` 指单人明确选中的非人类帝国，先用 `observe_empire` 绑定当前 session_id 和 player_id。普通玩家国操作不是这些接口的控制对象。写入须本次控制仍获准。科研与建设遵循各自模式，经营命令须匹配已生效的委托和控制范围。按 `get_status.discover` 取得当前工具名和参数，表中是内部方法名。默认带独立 operation_id 以便追查，兼容旧请求时以原始 schema 为准。
3. `paired_grant` 表示存在联机入口。必须重核同一局、双方认定的非人类国家、当前连接及 Hold、共同支持的动作与模式、明确方法授权。写入需 p0、country_id、对应 player_id、confirm 和 operation_id。追加与替换另需 append_fleet_orders 或 replace_fleet_orders，不能同时指定。民船、异常、表决和部分施工还有附加授权。动态能力或当前授权拒绝时即停止。此标记不证明双机实测或正式支持。具体校验见 [p0.ts](../../mcp-server/src/p0.ts) 与 [p0-business.ts](../../mcp-server/src/p0-business.ts)。
4. JSON 中每条记录的 profile 指向同名说明。read 列出读取途径，routes 是可选请求，select 中同一字段的值择一。set_domain_control 的 spFlags 和 mpFlags 按对应业务入口列出，其他方法的 mpFlags 只列联机附加确认。其余必填 ID、commit、精确草案与版本取实时 schema 和候选。没有 routes 时两模式均无等价写入，所列读取只用于核实上下文。
5. 提交前重新取得当前候选，拒绝身份、报价、目标或授权变化。不可把空报价填为零。提交后凭原 operation_id 查询 `get_control_state`，区分发出、引擎受理、队列、支付和最终状态。结果不明不重发。表中的“复核”是所需证据，未取得时保留未知。P2 表示缺少某个特定能力或原子保证，P3 是低优先级显示与组织操作。
6. 从仓库根目录运行 `node --test --test-reporter=tap mcp-server/test/upstream-180.mjs`，先按项目约定构建 MCP。U1.actionMatrix 已通过，逐项比对 full 和 compact 真实注册表的读取、方法、字段与可枚举值、动作授权过滤。无写入项验证关联读取和差距说明，未模拟命令存在。U1.discovery 覆盖所有本地业务动作。U1.scope 另比对单项授权与联机参数。游戏管道为合成数据，全表均未执行真实游戏写入。

## 本次修复与保留能力

|优先级|可复现场景及影响|落地与验证|
|---|---|---|
|P1|前哨缩略行没给全资源价格或对应另一艘船，展示空价订单会误导预算。|[菜单](../../mcp-server/src/player-menu.ts)只给同船完整报价，缺明细改为查精确星系。U1.outpost.quote、unknown、order 通过，覆盖 MOD 资源、报价失效、只查原单和吊销。|
|P1|繁忙科研船即时拒绝、追加合法，旧菜单遗漏调查或把即时证据改成真。|同一菜单按具体目标、队列模式和授权分开处理。U1.survey.append、grants、U1.missions 通过，覆盖天体、星系、项目与发掘。|
|P1|取消陆军或增援时只推荐行星施工读取，无法可靠定位付费项。自动设计的入口还列出无关查询。|[动作发现](../../mcp-server/src/player-tools.ts)提供 queue_sources 和专用设计读取，旧入口仍保留。U1.discovery 通过。|
|P2|把停泊地当母港、科研托管当自动选卡，或将路径等同于星系限行。|按模板、科研域和星系分别设置。U1.settingsMenu、U1.settingsInvalid、U1.settingsRoutes 和 U1.settingsReceipts 覆盖两套 MCP 注册表、授权、下单、查原号和回执字段。原生管道为测试夹具。|
|P2|同种标本可能对应多个展品，贸易条目无法说明是库存还是陈列。|[己方交易菜单](../../bridge/src/domains/diplomatic_trade_specimens.inc)仅附加唯一展品和自动购买标志。相同本地测试覆盖重复、复用、错误所有者、零 ID、false 与 null。|

保留专项能力，例如按存量与已付队列分开核舰队补员、船体成长阶段、逐项建设修理和替换、同一目标的普通科研取消与点数核对、双端特定事件的归档后选择、地战和实际领土更替。它们不依赖上游同名入口。长程记忆、固定治理周期和战略选择由 DSH 管理，当前工具只提供当次授权范围内的观测与执行。

## 逐项索引

### 已授权帝国的三科研域

读取 `get_research`、`get_research_control_state`。按 area 取当前槽、候选、累计点和 auto_research_enabled。非普通科技队列禁止普通取消。当前调整后研究总量和保留点，替换前比对 expected_current_tech_key。复查同一槽、排队项、已积累点、另两域。忙槽的偏好尚未开研。

本地核对 [economy_research.cpp](../../bridge/src/domains/economy_research.cpp)、[auto_research_action.hpp](../../bridge/include/domains/auto_research_action.hpp)、[empire_settings.hpp](../../bridge/include/domains/empire_settings.hpp)。

|上游行为|本地请求|范围、复现场景和取舍|
|---|---|---|
|[auto_research](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1373)|`set_domain_control(action=auto_research)`|用 area 和 enabled 明确单个科研域的目标开关。复核三域 auto_research_enabled。该偏好不改变插件科研托管状态，也不保证某项科技会自动推进。|
|[start_research](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L763)|`set_research`|tech_key 来自当前卡。单人忙槽默认仅登记偏好，替换须明确确认取消。联机按 Hold 和 replacement_eligible 约束。|
|[stop_research](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L307)|`set_research(action=cancel)`|科研 Hold、原键和唯一订单号。只取消普通单槽，必须核点数守恒。|

### 本国殖民地及目标槽位

读取 `get_planet_build_options`、`get_planets`、`get_construction_control_state`。planet_id、区划或区域、旧建筑和可用施工位。升级、替换、分区用原候选的具体 ID，并带 commit。按候选的调整成本和库存复检，预估工时不含前项等待。原订单核 queue_item_id、支付和入列，再比对落成建筑 ID、等级、区域或障碍消失。

本地核对 [construction_control.cpp](../../bridge/src/domains/construction_control.cpp)、[construction_native.cpp](../../bridge/src/domains/construction_native.cpp)、[construction_zone.inc](../../bridge/src/domains/construction_zone.inc)、[construction_blocker.inc](../../bridge/src/domains/construction_blocker.inc)、[p0_colony.inc](../../bridge/src/core/p0_colony.inc)。

|上游行为|本地请求|范围、复现场景和取舍|
|---|---|---|
|[build_building](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L769)|`queue_construction(construction_type=building)`|单人 queue_another 追加同类需显式唯一订单，联机无此变体。|
|[build_district](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L619)|`queue_construction(construction_type=district)`|联机不接收 queue_another。|
|[build_zone](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L631)|`queue_construction(construction_type=zone)`|联机除方法外还要授予该施工变体。|
|[clear_blocker](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L370)|`queue_construction(construction_type=clear_deposit_blocker)`|用可见 deposit_id，不能拼普通建筑键。|
|[upgrade_building](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L787)|`queue_construction(construction_type=upgrade_building)`|联机除方法外还要授予该施工变体。|

### 本国付款且拥有的施工、陆军、星基或造舰队列

读取 `get_planets`、`get_army_recruit_options`、`get_military_ship_build_options`、`get_fleets`。在 queue、recruitment_queue.items、build_queue、shipyard_queue 或 queued_items 找 queue_item_id。复核付款人、所属队列和当前相邻位置。操作资格由命令复验。取消退款按原保留和实退分开核对，不能默认全额。取消核原项消失、邻项保留与退款。升降每次验证一次相邻交换。

本地核对 [p0_domestic.inc](../../bridge/src/core/p0_domestic.inc)、[p0_colony.inc](../../bridge/src/core/p0_colony.inc)、[recruit.cpp](../../bridge/src/domains/recruit.cpp)、[starbase.hpp](../../bridge/include/domains/starbase.hpp)、[fleet_composition.hpp](../../bridge/include/domains/fleet_composition.hpp)。

|上游行为|本地请求|范围、复现场景和取舍|
|---|---|---|
|[cancel_army_recruitment](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L487)|`set_domain_control(action=cancel_queue)`|用征募页的 queue_item_id，非 army_id。无已验证付款人的条目不可推断可取消。|
|[cancel_construction](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/construction_targets_t378.py#L78)|`set_domain_control(action=cancel_queue)`|增援先查付费项关联，星基和行星各按自身队列定位。|
|[reorder_construction](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/construction_targets_t378.py#L79)|`set_domain_control(action=raise_queue)`<br>`set_domain_control(action=lower_queue)`|跨多位需每步重取当前位置，不批量盲移。|

### 本国星球、殖民地和岗位

读取 `get_planets`。management=true，分别选 jobs、buildings、districts、decisions、designations、ascension、resettlement。目标与原 ID 必须仍在同一所属范围。按决议、飞升、迁移候选的精确费用。开关和限额按原值复核，不能从字段缺失推断免费。复查具体 ID、等级、启用、岗位限额或迁出迁入两端人数。限额变更不保证即时满岗。

本地核对 [p0_colony.inc](../../bridge/src/core/p0_colony.inc)、[p0_designation.inc](../../bridge/src/core/p0_designation.inc)、[p0_labor.inc](../../bridge/src/core/p0_labor.inc)、[p0_decision.inc](../../bridge/src/core/p0_decision.inc)、[economy_research.cpp](../../bridge/src/domains/economy_research.cpp)。

|上游行为|本地请求|范围、复现场景和取舍|
|---|---|---|
|[ascend_colony](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1495)|`set_domain_control(action=ascend_colony)`|按本节条件复核|
|[change_job_automated_workforce_limit](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L297)|`set_domain_control(action=set_automated_job_limit)`|单独读取自动劳力上限。人工和自动额度不可互换。|
|[change_job_workforce_limit](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L287)|`set_domain_control(action=set_job_limit)`|绝对值 workforce_limit_raw，100000 为一单位。|
|[demolish_building](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L562)|`set_domain_control(action=destroy_building)`|按本节条件复核|
|[demolish_district](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/construction_targets_t378.py#L81)|`set_domain_control(action=destroy_district)`|按本节条件复核|
|[downgrade_building](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/construction_targets_t378.py#L82)|`set_domain_control(action=downgrade_building)`|按本节条件复核|
|[enact_planet_decision](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L785)|`set_domain_control(action=enact_decision)`|按本节条件复核|
|[prioritize_job](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1949)|`set_domain_control(action=set_favorite_job)`|勾选或撤销 favorite，核对同阶层被替换的岗位。|
|[resettle_population](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L534)|`set_domain_control(action=resettle_pop)`|同国 pop_group_id 与目标 colony，每次按原生批量迁移。|
|[set_colony_designation](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L548)|`set_domain_control(action=set_colony_designation)`<br>`set_domain_control(action=clear_colony_designation)`|指定类型或恢复自动判定。|
|[toggle_building_enabled](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/construction_targets_t378.py#L80)|`set_domain_control(action=toggle_building)`|按本节条件复核|
|[rename_planet](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/identity_actions_t378_targets.py#L17)†|无等价写入|P3 同名、翻译键和字面量可能绑定不同对象，影响后续按名称定位。按完整 ID 读取相关上下文。没有 planet 名称写回及多语言一致性证明，设计新名称接口限新设计。|
|[set_colony_automation](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/governance_local_t378_targets.py#L16)†|无等价写入|P2 开关原版自动经营会与 DSH 指令争抢资源。读取职位、建设和定位，显式下具体经营命令。恢复原版控制须走已有释放协议。|
|[set_pending_colony_designation](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/governance_local_t378_targets.py#L17)†|无等价写入|P2 殖民完成前缺少稳定 colony_id，抢设会串入旧槽。待正式建立后按返回的新 colony_id 设定位。|

### 本国国库及当前市场

读取 `get_economy`。market=true，固定商品、币种、方向、倍数或月单 ID。检查当期价格条件、政策和余额。核原始数量、总额和实际价格。月单上限按单位，更新不传 price 会清除价格限制。即时交易核双方资源差额。月单新增修改撤销先核订单，再看 history，月结需独立证据。

本地核对 [p0_market.inc](../../bridge/src/core/p0_market.inc)、[economy_research.cpp](../../bridge/src/domains/economy_research.cpp)。

|上游行为|本地请求|范围、复现场景和取舍|
|---|---|---|
|[market_buy_resource](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L781)|`set_domain_control(trade_side=buy, action=market_trade)`|按本节条件复核|
|[market_sell_resource](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L783)|`set_domain_control(trade_side=sell, action=market_trade)`|按本节条件复核|
|[set_monthly_trade](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1959)|`set_domain_control(action=monthly_trade_add)`<br>`set_domain_control(action=monthly_trade_update)`<br>`set_domain_control(action=monthly_trade_remove)`|修改或撤销时用 trade_id。|

### 本国政府、内阁和传统树

读取 `get_government`、`get_traditions`、`get_economy`。从政策组、法令、改革预览、议程或传统候选选键，确认冷却、槽位、前提、互斥和当前进度。核本次改革、传统、议程的条件化报价。法令维护费和一次支出分开。复查生效键、冷却、进度或解锁项，再比对实际支出。

本地核对 [government.cpp](../../bridge/src/domains/government.cpp)、[government_civics.inc](../../bridge/src/domains/government_civics.inc)、[government_traditions.inc](../../bridge/src/domains/government_traditions.inc)、[p0_edict.inc](../../bridge/src/core/p0_edict.inc)、[p0_domestic.inc](../../bridge/src/core/p0_domestic.inc)。

|上游行为|本地请求|范围、复现场景和取舍|
|---|---|---|
|[activate_ascension_perk](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L608)|`set_domain_control(action=ascension_perk)`|按本节条件复核|
|[activate_tradition](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L780)|`set_domain_control(action=tradition)`|按本节条件复核|
|[change_civics](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1890)|`set_domain_control(action=reform_government_civics)`|按本节条件复核|
|[disable_edict](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L586)|`set_domain_control(action=edict_remove)`|按本节条件复核|
|[enable_edict](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L575)|`set_domain_control(action=edict_add)`|按本节条件复核|
|[launch_council_agenda](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1493)|`set_domain_control(action=finish_council_agenda)`|按本节条件复核|
|[select_council_agenda](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1492)|`set_domain_control(action=set_council_agenda)`|按本节条件复核|
|[set_empire_policy](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L597)|`set_domain_control(action=policy)`|按本节条件复核|
|[add_council_position](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1533)†|无等价写入|P2 未开放内阁席位无法仅靠换人创建或解锁。已开放席位按 position_id 任免。无新增席位费用与回读证明。|
|[elect_ruler](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1851)†|无等价写入|P2 改选窗口和候选名单会过期，直接任免不能代表选举结果。可处理已公开且可选的事件，不能假定能够发起选举或投票。|
|[emergency_election](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1838)†|无等价写入|P2 改选窗口和候选名单会过期，直接任免不能代表选举结果。可处理已公开且可选的事件，不能假定能够发起选举或投票。|
|[faction_action](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1877)†|无等价写入|P2 派系专属行动可能修改支持度和资源。政策、法令和意识形态命令不能确认某个派系的具体行动。|
|[launch_council_agenda_early](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1494)†|`set_domain_control(action=finish_council_agenda_early)`|按本节条件复核|
|[rename_council_titles](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/identity_actions_t378_targets.py#L22)†|无等价写入|P3 同名、翻译键和字面量可能绑定不同对象，影响后续按名称定位。按完整 ID 读取相关上下文。没有 council_titles 名称写回及多语言一致性证明，设计新名称接口限新设计。|
|[rename_country](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/identity_actions_t378_targets.py#L18)†|无等价写入|P3 同名、翻译键和字面量可能绑定不同对象，影响后续按名称定位。按完整 ID 读取相关上下文。没有 country 名称写回及多语言一致性证明，设计新名称接口限新设计。|
|[rename_faction](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/identity_actions_t378_targets.py#L20)†|无等价写入|P3 同名、翻译键和字面量可能绑定不同对象，影响后续按名称定位。按完整 ID 读取相关上下文。没有 faction 名称写回及多语言一致性证明，设计新名称接口限新设计。|
|[rename_ruler_titles](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/identity_actions_t378_targets.py#L21)†|无等价写入|P3 同名、翻译键和字面量可能绑定不同对象，影响后续按名称定位。按完整 ID 读取相关上下文。没有 ruler_titles 名称写回及多语言一致性证明，设计新名称接口限新设计。|
|[set_ai_robot_settings](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1168)†|无等价写入|P2 本国机器人设置与全局 AI 控制、物种权利的作用范围不同。仅可改明确可见且可提交的政策或权利。缺独立设置回读。|
|[support_election_candidate](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1864)†|无等价写入|P2 改选窗口和候选名单会过期，直接任免不能代表选举结果。可处理已公开且可选的事件，不能假定能够发起选举或投票。|
|[unlock_council_position](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1517)†|无等价写入|P2 未开放内阁席位无法仅靠换人创建或解锁。已开放席位按 position_id 任免。无新增席位费用与回读证明。|

### 本国候选池、在任领袖和明确职位

读取 `get_leaders`、`get_government`、`get_fleets`、`get_colonies`、`get_armies`、`get_diplomacy`、`get_diplomatic_actions`。刷新 assignments、特质、招聘或解职候选，核职业、目标职务、原职和替换者 ID。核招聘支出、特质点、任命冷却和冲突。招聘后以当前领袖身份重读。换职检查新旧两席、原任者、冷却与剩余可选特质。

本地核对 [leader_orders_recruitment.inc](../../bridge/src/domains/leader_orders_recruitment.inc)、[leader_orders_assignments.inc](../../bridge/src/domains/leader_orders_assignments.inc)、[leader_orders_fleet.inc](../../bridge/src/domains/leader_orders_fleet.inc)、[leader_orders_envoy.inc](../../bridge/src/domains/leader_orders_envoy.inc)、[leader_orders_receipt.inc](../../bridge/src/domains/leader_orders_receipt.inc)。

|上游行为|本地请求|范围、复现场景和取舍|
|---|---|---|
|[assign_council_leader](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L834)|`set_domain_control(action=assign_council)`|按本节条件复核|
|[assign_diplomatic_leader](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1084)|`set_domain_control(action=assign_envoy)`<br>`set_domain_control(action=change_envoy_task)`<br>`set_domain_control(action=assign_first_contact)`<br>`propose_diplomatic_action(action=action_improve_relation/action_harm_relation)`|首次接触按 first_contact_id，联邦或共同体按职位。改善或损害关系用外交行动和 envoy_id。|
|[assign_fleet_commander](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L828)|`set_domain_control(action=assign_fleet_leader)`|按本节条件复核|
|[assign_governor](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L831)|`set_domain_control(action=assign_governor)`|按本节条件复核|
|[assign_scientist](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L825)|`order_survey(action=assign_scientist)`<br>`set_domain_control(action=assign_fleet_leader)`|科研船需匹配已核实的科学家。|
|[dismiss_civilian_leader](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L819)|`set_domain_control(action=dismiss_leader)`|核对 civilian_leader 的现职和原生可解职结果。|
|[dismiss_commander](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L822)|`set_domain_control(action=dismiss_leader)`|核对 commander 的现职和原生可解职结果。|
|[hire_commander](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L816)|`set_domain_control(action=hire_leader)`|筛选 commander 的现行候选，提交 leader_id。 始终以本地职业与当前招聘资格复核。|
|[hire_official](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L813)|`set_domain_control(action=hire_leader)`|筛选 official 的现行候选，提交 leader_id。 始终以本地职业与当前招聘资格复核。|
|[hire_scientist](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L810)|`set_domain_control(action=hire_leader)`|筛选 scientist 的现行候选，提交 leader_id。 始终以本地职业与当前招聘资格复核。|
|[select_leader_trait](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1551)|`set_domain_control(action=choose_leader_trait)`|按本节条件复核|
|[hire_and_assign_leader](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1903)†|分步组合<br>`set_domain_control(action=hire_leader)`<br>`set_domain_control(action=assign_council)`<br>`set_domain_control(action=assign_governor)`<br>`set_domain_control(action=assign_fleet_leader)`|P2 招聘和任职中间可能失去职位。拆成两个订单，招聘回读后刷新岗位。第二步失败保留已雇用身份，禁止重复招聘。|
|[rename_leader](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/identity_actions_t378_targets.py#L18)†|无等价写入|P3 同名、翻译键和字面量可能绑定不同对象，影响后续按名称定位。按完整 ID 读取相关上下文。没有 leader 名称写回及多语言一致性证明，设计新名称接口限新设计。|
|[set_autopick_leader_traits](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1825)†|`set_domain_control(action=set_autopick_leader_traits)`|按本节条件复核|

### 本国物种、模板及实际殖民地

读取 `get_species`、`get_planets`、`get_situations`。核对 species_id、当前模板目录、特质预算、权利组、母种和改造目标。检查原生许可、冷却、项目成本。创建模板不等于付清改造费。检查权利或新旧模板 ID，再查项目创建、完工与实际物种转换。

本地核对 [species_browser.inc](../../bridge/src/domains/species_browser.inc)、[species_modification_read.inc](../../bridge/src/domains/species_modification_read.inc)、[species_modification_receipt.inc](../../bridge/src/domains/species_modification_receipt.inc)、[species_uplift.inc](../../bridge/src/domains/species_uplift.inc)、[p0_species_rights.inc](../../bridge/src/core/p0_species_rights.inc)。

|上游行为|本地请求|范围、复现场景和取舍|
|---|---|---|
|[apply_species_template](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1618)|`set_domain_control(action=apply_species_template)`|按本节条件复核|
|[create_species_template](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1588)|`set_domain_control(action=create_species_template)`|按本节条件复核|
|[delete_species_template](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1573)|`set_domain_control(action=delete_species_template)`|按本节条件复核|
|[reset_species_rights](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1164)|`set_domain_control(action=reset_species_rights)`|按本节条件复核|
|[set_default_species](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1166)|`set_domain_control(action=set_default_species)`|按本节条件复核|
|[set_default_species_rights](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1162)|`set_domain_control(action=set_default_species_right)`|不带 species_id。|
|[set_species_rights](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1160)|`set_domain_control(action=set_species_right)`|逐项 right_group、right_key 复验。|
|[update_species_template](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1603)|`set_domain_control(action=modify_species_template)`|按本节条件复核|
|[create_and_apply_species_template](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1633)†|分步组合<br>`set_domain_control(action=create_species_template)`<br>`set_domain_control(action=apply_species_template)`|P2 建成后应用项目可能因人口、费用变化被拒。分两步确认新模板 ID，按最新殖民地再开项目，失败不得重建模板。|
|[rename_species](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/identity_actions_t378_targets.py#L19)†|无等价写入|P3 同名、翻译键和字面量可能绑定不同对象，影响后续按名称定位。按完整 ID 读取相关上下文。没有 species 名称写回及多语言一致性证明，设计新名称接口限新设计。|
|[uplift_species](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1648)†|`set_domain_control(action=begin_uplifting)`|按本节条件复核|

### 已授权帝国的科研船、领航科学家和可见目标

读取 `get_fleets`、`get_star_systems`、`get_situations`。按 science_fleet_id、system_id 和可见行星或项目精确重查。即时、追加、替换独立判断。此页核原生命令资格、路径、任务与队列冲突，不推断未知消耗。逐个核对原生 order_id、目标、贡献和未派发清单。测绘、研究或事件推进需另读目标。

本地核对 [fleet_native.cpp](../../bridge/src/domains/fleet_native.cpp)、[fleet_control.cpp](../../bridge/src/domains/fleet_control.cpp)、[survey_observer.inc](../../bridge/src/domains/survey_observer.inc)、[system_projects.inc](../../bridge/src/domains/system_projects.inc)、[archaeology.cpp](../../bridge/src/domains/archaeology.cpp)。

|上游行为|本地请求|范围、复现场景和取舍|
|---|---|---|
|[assign_special_project](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L739)|`order_survey(action=collect_data)`|project_id 或目标星系二选一。不可因追加有效而声称可以立即接单。|
|[excavate_archaeological_site](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L751)|`order_survey(action=excavate_site)`|现场 site_id，考古事件另走 resolve_event。|
|[leave_archaeological_site](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1377)|无等价写入|P2 清空全船队列可能误删其他研究且考古归属未清。缺少退出发掘的可靠目标绑定和清退回读，不用清队替代。|
|[research_anomaly](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L715)|`order_survey(action=research_anomaly)`|选 planet_id 或 target_system_id，联机还需 research_anomaly 授权。核 anomaly_finishes。|
|[survey_system](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L798)|`order_survey`|省略 action。原生忙碌时只凭 native_append_valid 提供追加。核 survey_commits。|

### 本国特殊项目和现有研究队列

读取 `get_situations`、`get_research`。projects=true 选本国 project_id，分开判定科研项目和舰船收集。项目研究消耗与开启条件按项目候选，不套用普通科技成本。追踪项目状态和实际完成事件。普通科技取消不能清除项目。

本地核对 [situation_log.cpp](../../bridge/src/domains/situation_log.cpp)、[economy_research.cpp](../../bridge/src/domains/economy_research.cpp)。

|上游行为|本地请求|范围、复现场景和取舍|
|---|---|---|
|[cancel_special_project](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1375)|无等价写入|P2 取消混合队列可能破坏研究点或误停普通科技。受保护队列拒绝普通取消。未取得项目专用取消的原子回读。|
|[start_special_project](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L727)|`set_domain_control(action=start_special_project)`|只处理可进入本国研究队列的条目。|

### 本国持有控制权的舰队及可见星系

读取 `get_star_systems`、`get_fleets`、`get_galaxy`。核对原生路径、目标、旁路出口和当前任务，restricted_by_empire 仅是本国标记。可达性和队列冲突由原生检查。未返回费用则保持未知。读原生订单、队首、当前位置、抵达和目标访问状态。不可由限行标志推导真实路径。

本地核对 [navigation.cpp](../../bridge/src/domains/navigation.cpp)、[move_receipt.inc](../../bridge/src/domains/move_receipt.inc)、[space.cpp](../../bridge/src/domains/space.cpp)、[system_restriction_action.hpp](../../bridge/include/domains/system_restriction_action.hpp)、[system_restrictions.hpp](../../bridge/include/domains/system_restrictions.hpp)。

|上游行为|本地请求|范围、复现场景和取舍|
|---|---|---|
|[explore_bypass](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/navigation_actions_t378_targets.py#L24)|`order_fleet_move(action=explore_bypass)`|核对 bypass_id，有多出口时明确 destination_bypass_id。|
|[move_fleet](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L775)|`order_fleet_move`|省略 action，按 system_id 移动。|
|[orbit_planet](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/navigation_actions_t378_targets.py#L16)|`order_fleet_move(action=orbit_planet)`|明确 planet_id。|
|[set_system_restriction](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L321)|`set_domain_control(action=set_system_restriction)`|按 system_id 取 restriction_check，用 restricted 明确限行或解除。核对 restricted_by_empire 和其他星系标记，已有舰队路线是否重算需另查。|
|[use_bypass](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/navigation_actions_t378_targets.py#L25)|`order_fleet_move(action=use_bypass)`|核对 bypass_id，有多出口时明确 destination_bypass_id。|
|[lock_bypass](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/navigation_actions_t378_targets.py#L26)†|无等价写入|P2 封闭旁路会同时改变多条路线。只能读取、探索或使用合法路径。没有封闭资格和反向开放回读。|
|[move_fleet_to_coordinate](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/navigation_actions_t378_targets.py#L15)†|无等价写入|P2 坐标缺失场景和目标参考系时会把船送错位置。支持星系、天体和旁路。缺少任意坐标的规范化及双端验证。|
|[rename_system](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/identity_actions_t378_targets.py#L17)†|无等价写入|P3 同名、翻译键和字面量可能绑定不同对象，影响后续按名称定位。按完整 ID 读取相关上下文。没有 system 名称写回及多语言一致性证明，设计新名称接口限新设计。|
|[rename_waystation_network](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/identity_actions_t378_targets.py#L23)†|无等价写入|P3 同名、翻译键和字面量可能绑定不同对象，影响后续按名称定位。按完整 ID 读取相关上下文。没有 waystation_network 名称写回及多语言一致性证明，设计新名称接口限新设计。|

### 本国工程船和可见建设地

读取 `get_star_systems`、`get_fleets`。用 constructor_fleet_id 精确查系统或矿藏。核同一船、目标、native_valid、完整报价和队列模式。全资源原值与可负担性分开。前哨报价不全则下钻。单人尊重原生资格，联机另拒赤字。核原单、实际支付和进度。前哨须已建成并取得系统归属，轨道站须核对应天体和具体站型。

本地核对 [outpost.cpp](../../bridge/src/domains/outpost.cpp)、[space_station.inc](../../bridge/src/domains/space_station.inc)、[space_station_receipt.inc](../../bridge/src/domains/space_station_receipt.inc)、[fleet_control.cpp](../../bridge/src/domains/fleet_control.cpp)、[p0_business.cpp](../../bridge/src/core/p0_business.cpp)。

|上游行为|本地请求|范围、复现场景和取舍|
|---|---|---|
|[build_mining_station](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L801)|`order_build_outpost(station_type=mining_station)`|明确 planet_id 和所在星系。只能采用该站型的原生候选。|
|[build_outpost](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L807)|`order_build_outpost`|省略 station_type、planet_id。先核 outpost_probe_fleet_id 与 cost_complete。|
|[build_research_station](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L804)|`order_build_outpost(station_type=research_station)`|明确 planet_id 和所在星系。只能采用该站型的原生候选。|
|[build_observation_station](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1931)†|`order_build_outpost(station_type=observation_station)`|明确 planet_id 和所在星系。只能采用该站型的原生候选。|

### 本国巨构、工程船和已知站址

读取 `get_special_expansion_options`、`get_fleets`、`get_star_systems`。复制候选 type、目标、天体或朝向系统。升级和拆除按已核 megastructure_id。区分开工、升级、拆除的资格与本次可核实费用。按原订单检查开工、进度、目标等级或拆除是否真的生效。

本地核对 [special_native.cpp](../../bridge/src/domains/special_native.cpp)、[special_upgrade.inc](../../bridge/src/domains/special_upgrade.inc)、[special_lifecycle.inc](../../bridge/src/domains/special_lifecycle.inc)、[special_receipt.inc](../../bridge/src/domains/special_receipt.inc)。

|上游行为|本地请求|范围、复现场景和取舍|
|---|---|---|
|[build_megastructure](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1286)|`order_build_special_expansion`|省略 action，站址和 type 不可跨系统混用。|
|[upgrade_megastructure](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1288)|`order_build_special_expansion(action=upgrade)`|按本节条件复核|
|[abort_dismantle_megastructure](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1292)†|`order_build_special_expansion(action=abort_dismantle)`|按本节条件复核|
|[build_megastructure_module](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1294)†|无等价写入|P2 巨构组件和本体拥有不同 ID，误用本体拆除可能整座报废。无已核组件插槽和定价，不用本体升级或拆除代替。|
|[dismantle_megastructure](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1290)†|`order_build_special_expansion(action=dismantle)`|按本节条件复核|
|[dismantle_megastructure_module](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1296)†|无等价写入|P2 巨构组件和本体拥有不同 ID，误用本体拆除可能整座报废。无已核组件插槽和定价，不用本体升级或拆除代替。|
|[overclock_megastructure](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1298)†|无等价写入|P2 超频可能改变维护与持续效果。未证实切换字段、持续期和费用来源。保留逐级升级。|

### 本国船坞、已选殖民物种和可见宜居星球

读取 `get_colony_ship_build_options`、`get_colonization_options`、`get_fleets`、`get_colonies`。核对本国船坞、居民、目标资格及船上真实种族。造船与殖民的控制独立。船价按当前船坞和物种报价，殖民资格单独检查。分别追踪建造、船体出现、登陆、殖民开始与殖民地实际完成。

本地核对 [colonizer_build.cpp](../../bridge/src/domains/colonizer_build.cpp)、[colonization.cpp](../../bridge/src/domains/colonization.cpp)、[colonization_observer.inc](../../bridge/src/domains/colonization_observer.inc)、[colony_resolver.cpp](../../bridge/src/domains/colony_resolver.cpp)。

|上游行为|本地请求|范围、复现场景和取舍|
|---|---|---|
|[build_colony_ship](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L793)|`build_colony_ship`|先取造船候选，核对船型和物种。|
|[colonize_with_existing_ship](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L795)|`order_colonization`|现有实际殖民船，以 colonizing_species_id 为准。|

### 本国可改造天体

读取 `get_planets`。terraforming 区段，给出 planet_id 和原生转换选项或当前活动。起始支出、耗时、取消退款分别核对。复查项目、进度和最终星球类型。

本地核对 [terraforming.cpp](../../bridge/src/domains/terraforming.cpp)。

|上游行为|本地请求|范围、复现场景和取舍|
|---|---|---|
|[cancel_terraforming](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L517)|`set_domain_control(action=cancel_terraforming)`|按本节条件复核|
|[start_terraforming](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L502)|`set_domain_control(action=start_terraforming)`|按本节条件复核|
|[terraform_fleet](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1300)†|无等价写入|P2 舰队专属环境改造有不同发令者和资格。仅有已核天体改造，不能用同名行为替代。|

### 本国征兵地、陆军、运输舰和允许登陆的天体

读取 `get_army_recruit_options`、`get_armies`、`get_invasion_options`、`get_fleets`。核征兵物种、当前队列、陆军实际位置、行星、运输舰、战况和原生合法性。按征募单与实际支付核算，运输资格另查。解散不推定退款。核 queue_item_id 到 army_id、登船成员、登陆和地战结局。占领不等于取得所有权。

本地核对 [recruit.cpp](../../bridge/src/domains/recruit.cpp)、[recruit_orders.cpp](../../bridge/src/domains/recruit_orders.cpp)、[embark.cpp](../../bridge/src/domains/embark.cpp)、[ground_landing.inc](../../bridge/src/domains/ground_landing.inc)、[invasion.cpp](../../bridge/src/domains/invasion.cpp)。

|上游行为|本地请求|范围、复现场景和取舍|
|---|---|---|
|[disband_army](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1680)|`order_army_action(action=disband)`|核对星球和单个 army_id。|
|[embark_armies](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1667)|`order_army_action(action=embark/embark_all)`|全部登舰时省略 army_id。|
|[land_armies](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/navigation_actions_t378_targets.py#L32)|`order_army_action(action=land/invade)`|整支运输舰队，入侵须核真实敌对关系与登陆候选。|
|[recruit_army](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L470)|`recruit_army`|每一单位独立 build_token，不确定结果只查原单。|
|[rename_army](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/identity_actions_t378_targets.py#L19)†|无等价写入|P3 同名、翻译键和字面量可能绑定不同对象，影响后续按名称定位。按完整 ID 读取相关上下文。没有 army 名称写回及多语言一致性证明，设计新名称接口限新设计。|

### 本国星球的征募设置

读取 `get_planets`、`get_armies`。核对当前星球所有权和 selected。这两项只改偏好，不提交新征募。复查部署或征募纳入状态，不从偏好推断已出兵。

本地核对 [army_settings.hpp](../../bridge/include/domains/army_settings.hpp)、[embark_actions.inc](../../bridge/src/domains/embark_actions.inc)、[embark.cpp](../../bridge/src/domains/embark.cpp)。

|上游行为|本地请求|范围、复现场景和取舍|
|---|---|---|
|[toggle_colony_include_in_army_builder](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1706)|`set_domain_control(action=set_army_builder_inclusion)`|按本节条件复核|
|[toggle_planet_army_deploy_in_orbit](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1693)|`set_domain_control(action=set_army_deploy_in_orbit)`|按本节条件复核|

### 本国船坞、星基与可用槽位

读取 `get_military_ship_build_options`、`get_fleets`。按 starbase_id 选合法设计、槽位、现装键或升级目标，区分普通造船和 starbase_management。核当前造价、队列与库存。平台升级要核所有需要支付的改装项。入列后分别查订单、船体、安装槽位或等级。平台还要核实际改装。

本地核对 [starbase.inc](../../bridge/src/domains/starbase.inc)、[starbase_platform.inc](../../bridge/src/domains/starbase_platform.inc)、[starbase_installation.inc](../../bridge/src/domains/starbase_installation.inc)、[starbase_refits.inc](../../bridge/src/domains/starbase_refits.inc)、[starbase.hpp](../../bridge/include/domains/starbase.hpp)。

|上游行为|本地请求|范围、复现场景和取舍|
|---|---|---|
|[build_ship](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L791)|`build_military_ship`|按船坞和真实设计候选下单。联机民船还需 build_civilian_ship。|
|[dismantle_starbase](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/construction_targets_t378.py#L83)|无等价写入|P2 整站降级或拆除可能丧失控制权及付费队列。仅可拆明示部件。无整站后继状态、领土和全部退款联合保证。|
|[dismantle_starbase_component](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/construction_targets_t378.py#L85)|`set_domain_control(category=building/module, action=starbase_dismantle)`|限已安装且键匹配的部件。|
|[downgrade_starbase](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/construction_targets_t378.py#L84)|无等价写入|P2 整站降级或拆除可能丧失控制权及付费队列。仅可拆明示部件。无整站后继状态、领土和全部退款联合保证。|
|[set_starbase_building](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L655)|`set_domain_control(category=building, action=starbase_construction)`|建筑、模块须给 slot_index，升级按等级键。|
|[set_starbase_module](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L643)|`set_domain_control(category=module, action=starbase_construction)`|建筑、模块须给 slot_index，升级按等级键。|
|[upgrade_starbase](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L789)|`set_domain_control(category=upgrade, action=starbase_construction)`|建筑、模块须给 slot_index，升级按等级键。|
|[upgrade_defense_platforms](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1251)†|`set_domain_control(action=starbase_upgrade_platforms)`|按已核平台整体升级清单。|

### 本国设计目录、具体舰船与现存引用

读取 `get_ship_designs`、`get_ship_design_options`、`validate_ship_design`、`get_fleets`。按 design_id、船体、区段、组件和版本复核。分页看现役、模板、已付费订单及其升级目标。先验证布局与原生资格，设计修改不重算既有已付订单。新建和升级另取实价。核新旧 ID、目录版本、模板与升级引用。已付款订单按原设计交付，改图不代表已改装。

本地核对 [designs.cpp](../../bridge/src/domains/designs.cpp)、[design_draft.cpp](../../bridge/src/domains/design_draft.cpp)、[design_catalog.cpp](../../bridge/src/domains/design_catalog.cpp)、[design_pair.hpp](../../bridge/include/domains/design_pair.hpp)、[p0_design.inc](../../bridge/src/core/p0_design.inc)。

|上游行为|本地请求|范围、复现场景和取舍|
|---|---|---|
|[configure_auto_ship_design](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L438)|`set_domain_control(action=auto_ship_design)`|按本节条件复核|
|[create_ship_design_value](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L396)|`create_ship_design`|按本节条件复核|
|[delete_ship_design](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L422)|`set_domain_control(action=delete_ship_design)`|按本节条件复核|
|[set_ship_design_upgrade_target](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L454)|无等价写入|P2 逐船改目标时，模板替换会影响不相关舰船，可能改变付费改装意图。已能读逐船、模板和船坞的升级引用。可显式改模板或替换设计，不能借此承诺只改指定船。|
|[update_ship_design_value](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L409)|`update_ship_design(revision_mode=save_as_new_design/native_replace/native_template_replace)`|同 ID 的 native_component_edit 还有更严格的单人限制，不能移用于联机。|

### 已授权国所有且控制的舰队

读取 `get_fleets`、`get_military_action`、`get_military_ship_build_options`、`get_star_systems`。在 `get_military_ship_build_options` 使用 starbase_management=true 查询本国星港。按 fleet_id 和 action 检查当前队列、目标、战斗状态及 native_valid，不能跨国选用同槽位。原生资格和路径优先。升级、维修和增援仅按可核实费用计，不用估值代替扣款。核 fleet_results、订单、抵达、舰体成员和修复进度。命令受理和实际结局分步。

本地核对 [military.cpp](../../bridge/src/domains/military.cpp)、[fleet_group.cpp](../../bridge/src/domains/fleet_group.cpp)、[fleet_control.cpp](../../bridge/src/domains/fleet_control.cpp)、[home_base.hpp](../../bridge/include/domains/home_base.hpp)、[empire_settings.hpp](../../bridge/include/domains/empire_settings.hpp)。

|上游行为|本地请求|范围、复现场景和取舍|
|---|---|---|
|[cancel_fleet_orders](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/navigation_actions_t378_targets.py#L17)|`order_military_action(action=clear_orders)`<br>`order_fleet_move(action=cancel)`<br>`order_build_special_expansion(action=cancel)`|分清整队清空和按 native_order_id 精确取消。|
|[create_fleet](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1243)|`order_military_action(action=split_ship)`|以指定可拆 ship_id 独立成军，不构造空模板。|
|[disband_fleet](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1245)|无等价写入|P2 误解散整支编队会永久损失舰船。无逐舰销毁与所属队列保护。合并仅迁移舰船。|
|[fleet_mia](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/navigation_actions_t378_targets.py#L18)|`order_military_action(action=go_mia)`|仅支持 return_home 模式，进入失踪状态不代表已回港。|
|[follow_fleet](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/navigation_actions_t378_targets.py#L23)|`order_military_action(action=follow_fleet)`|按本节条件复核|
|[merge_fleets](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L797)|`order_military_action(action=merge)`|按本节条件复核|
|[repair_fleet](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L691)|`order_military_action(action=repair)`|按本节条件复核|
|[return_fleet_to_base](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L703)|`order_military_action(action=return_to_base)`|命令返回与改设母港互不替代。|
|[set_fleet_stance](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/navigation_actions_t378_targets.py#L19)|`order_military_action(action=stance)`|按本节条件复核|
|[set_home_base](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1242)|`order_military_action(action=set_home_base)`|用 fleet_id 和本国拥有且控制的 starbase_id 预检。回读同一模板的 home_starbase_id 和人工编辑标记，保留模板数量及付费队列。设置母港不下达移动命令。|
|[transfer_ships](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1244)|分步组合<br>`order_military_action(action=split_ship/merge)`|P2 指定子集转移没有原子操作，中途可能重编或失去控制。先拆一艘并确认新舰队，再检查能否与目标合并。每步单独复核，不冒充一次转移。|
|[upgrade_fleet](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L667)|`order_military_action(action=upgrade)`|用确切 construction_queue_id。|
|[activate_cloaking](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/navigation_actions_t378_targets.py#L29)†|无等价写入|P2 隐形切换影响暴露风险和冷却。缺少可见侦测环境、资格及实际切换回读。|
|[active_reconnaissance](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/navigation_actions_t378_targets.py#L27)†|无等价写入|P2 专属舰队任务有不同角色和持续状态。已有移动、跟随和调查，只按各自合法目标使用。缺少这些任务的独立开始、终止证明。|
|[assist_detection](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/navigation_actions_t378_targets.py#L22)†|无等价写入|P2 专属舰队任务有不同角色和持续状态。已有移动、跟随和调查，只按各自合法目标使用。缺少这些任务的独立开始、终止证明。|
|[deactivate_cloaking](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/navigation_actions_t378_targets.py#L30)†|无等价写入|P2 隐形切换影响暴露风险和冷却。缺少可见侦测环境、资格及实际切换回读。|
|[rename_fleet](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/identity_actions_t378_targets.py#L16)†|无等价写入|P3 同名、翻译键和字面量可能绑定不同对象，影响后续按名称定位。按完整 ID 读取相关上下文。没有 fleet 名称写回及多语言一致性证明，设计新名称接口限新设计。|
|[rename_ship](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/identity_actions_t378_targets.py#L16)†|无等价写入|P3 同名、翻译键和字面量可能绑定不同对象，影响后续按名称定位。按完整 ID 读取相关上下文。没有 ship 名称写回及多语言一致性证明，设计新名称接口限新设计。|
|[set_fleet_automation](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/navigation_actions_t378_targets.py#L28)†|无等价写入|P2 舰队长期偏好会改变后续路径、作战或成长，可能覆盖任务。可依当前状态指定具体行动。没有这些持续设置对应的执行与状态读取，不能套用普通 stance。|
|[set_force_evasive_pathfinding](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/navigation_actions_t378_targets.py#L31)†|无等价写入|P2 舰队长期偏好会改变后续路径、作战或成长，可能覆盖任务。可依当前状态指定具体行动。没有这些持续设置对应的执行与状态读取，不能套用普通 stance。|
|[set_space_fauna_growth_stance](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/navigation_actions_t378_targets.py#L20)†|无等价写入|P2 舰队长期偏好会改变后续路径、作战或成长，可能覆盖任务。可依当前状态指定具体行动。没有这些持续设置对应的执行与状态读取，不能套用普通 stance。|
|[switch_fleet_mission](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/navigation_actions_t378_targets.py#L21)†|无等价写入|P2 专属舰队任务有不同角色和持续状态。已有移动、跟随和调查，只按各自合法目标使用。缺少这些任务的独立开始、终止证明。|
|[toggle_fleet_rally_troops](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1719)†|无等价写入|P2 舰队长期偏好会改变后续路径、作战或成长，可能覆盖任务。可依当前状态指定具体行动。没有这些持续设置对应的执行与状态读取，不能套用普通 stance。|

### 本国实舰关联的舰队模板和付费订单

读取 `get_fleets`、`get_ship_designs`、`get_military_action`。composition=true 按 template_id、design_id、stage_index 读实际、目标、已付和在途。修改前校验原数。补员核报价和实际队列记录。减到零可能撤销关联已付订单，须核退款。先查模板和原单，再逐艘追踪交付、并入、去向及实际改装。

本地核对 [template_retrofit.cpp](../../bridge/src/domains/template_retrofit.cpp)、[fleet_group.cpp](../../bridge/src/domains/fleet_group.cpp)、[fleet_control.cpp](../../bridge/src/domains/fleet_control.cpp)、[fleet_composition.hpp](../../bridge/include/domains/fleet_composition.hpp)。

|上游行为|本地请求|范围、复现场景和取舍|
|---|---|---|
|[add_fleet_template_ship](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1247)|`order_military_action(action=template_add_one)`|用 expected_template_id、expected_desired 防范过期。|
|[copy_fleet_template](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L345)|无等价写入|P2 空模板没有已验证的实舰反向引用，可能误指付费占位。仅修改与己方舰队双向核实的模板，空模板生命周期不能由此推断。|
|[create_fleet_template](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L333)|无等价写入|P2 空模板没有已验证的实舰反向引用，可能误指付费占位。仅修改与己方舰队双向核实的模板，空模板生命周期不能由此推断。|
|[destroy_fleet_template](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L357)|无等价写入|P2 空模板没有已验证的实舰反向引用，可能误指付费占位。仅修改与己方舰队双向核实的模板，空模板生命周期不能由此推断。|
|[overwrite_fleet_template](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1246)|无等价写入|P2 直接照现役数量覆盖会抹去缺额、增援和付费意图。可按设计和阶段显式逐项调整配额，逐笔核准备料，不支持覆盖整个模板。|
|[reinforce_selected_fleet](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L679)|`order_military_action(action=reinforce)`|核实实际舰船去向。|
|[remove_fleet_template_ship](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1248)|`order_military_action(action=template_remove_one)`|用 expected_template_id、expected_desired 防范过期。|
|[retrofit_template_design](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1249)|`set_domain_control(action=retrofit_fleet_template)`|刷新 retrofit_options 和受影响成长阶段，实舰升级另下单。|
|[split_fleet_template](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1250)†|`order_military_action(action=split_template)`|核实实际舰船去向。|

### 本国可见事件、局势和事件链

读取 `get_pending_events`、`get_event_details`、`get_situations`、`get_control_state`。取实例、最新 token、真实 option_index 和可选性。局势看 approach_key，事件链核 chain_key。选项费用、截止期、自动接受和条件以该次原生选项为准。重读原单与实例。区分切换对话、选项生效、事件关闭和后续影响。

本地核对 [event_source.cpp](../../bridge/src/domains/event_source.cpp)、[event_options.cpp](../../bridge/src/domains/event_options.cpp)、[event_chains.cpp](../../bridge/src/domains/event_chains.cpp)、[event_chain_commands.inc](../../bridge/src/domains/event_chain_commands.inc)、[situation_log.cpp](../../bridge/src/domains/situation_log.cpp)。

|上游行为|本地请求|范围、复现场景和取舍|
|---|---|---|
|[pin_event_chain](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L257)|`set_domain_control(action=pin_event_chain)`|按本节条件复核|
|[select_event_option](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1099)|`resolve_event`|普通、发掘、谍报分别用自身来源和标识。联机特殊事件先 archive，双端确认后才按协议 select。|
|[set_situation_approach](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1496)|`set_domain_control(action=situation)`|按本节条件复核|
|[track_event_chain](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L256)|`set_domain_control(action=track_event_chain)`|按本节条件复核|

### 本国首次接触

读取 `get_diplomacy`、`get_leaders`。first_contacts=true，按 first_contact_id 核当前进度和可派遣者。没有单独的 UI 标记报价。复查接触进度与领袖，不能从派人推断已置顶。

本地核对 [first_contact.hpp](../../bridge/include/domains/first_contact.hpp)、[leader_orders_assignments.inc](../../bridge/src/domains/leader_orders_assignments.inc)。

|上游行为|本地请求|范围、复现场景和取舍|
|---|---|---|
|[pin_first_contact](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L255)|无等价写入|P3 首次接触与普通事件链可能同名或共用显示位置。可查询并派特使。未核实该对象的 UI 追踪和置顶持久化，不套用 chain_key。|
|[track_first_contact](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L254)|无等价写入|P3 首次接触与普通事件链可能同名或共用显示位置。可查询并派特使。未核实该对象的 UI 追踪和置顶持久化，不套用 chain_key。|

### 受控帝国、可见宣称及交战双方

读取 `get_claim`、`get_war_options`、`get_wars`、`get_diplomatic_actions`。取目标体系、参战方、war_id、合法战争理由、战争目标和可用和谈项。宣称逐级核影响力。战争、和谈按原生资格和条款核验，不预扣猜测费用。查宣称层级或实际战争 ID 与参与者。和谈仍需核结束日、条款和停战。不可由战争页消失单独断言和平。

本地核对 [claims.cpp](../../bridge/src/domains/claims.cpp)、[war_actions.cpp](../../bridge/src/domains/war_actions.cpp)、[war_actions_defender.inc](../../bridge/src/domains/war_actions_defender.inc)、[p0_effects.cpp](../../bridge/src/core/p0_effects.cpp)。

|上游行为|本地请求|范围、复现场景和取舍|
|---|---|---|
|[add_system_claim](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L274)|`claim(remove=false)`|每次加一层。|
|[declare_war](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L243)|`declare_war`|只复制当前目标对应的有效战争组合。|
|[offer_force_demands](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L251)|`offer_peace(peace_status=demand_surrender)`|按本节条件复核|
|[offer_status_quo_peace](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L247)|`offer_peace(peace_status=status_quo)`|按本节条件复核|
|[offer_surrender](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L249)|`offer_peace(peace_status=surrender)`|按本节条件复核|
|[remove_system_claim](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L275)|`claim(remove=true)`|每次减一层，不猜测退款。|
|[set_defender_war_goal](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L245)|`propose_diplomatic_action(action=set_defender_war_goal)`|只按防守方身份和活跃战争复验。|

### 本国和已接触或已授权接触的目标

读取 `get_diplomatic_actions`、`get_diplomatic_offers`、`get_diplomacy`。精确目标、行动、方向、协议或提案 ID。只从可见列表和可提交变体选取，不根据关系好恶自行判定。检查行动支出、折扣、冷却和接受意愿。接受预测不能当作签约。查原单、对方答复和实际关系或协议。关联主客体和生效时间，未知状态不自动重提。

本地核对 [diplomatic_action.cpp](../../bridge/src/domains/diplomatic_action.cpp)、[diplomatic_inbox.cpp](../../bridge/src/domains/diplomatic_inbox.cpp)、[diplomatic_observation.inc](../../bridge/src/domains/diplomatic_observation.inc)、[diplomatic_preftl.inc](../../bridge/src/domains/diplomatic_preftl.inc)、[diplomatic_action.hpp](../../bridge/include/domains/diplomatic_action.hpp)。

|上游行为|本地请求|范围、复现场景和取舍|
|---|---|---|
|[change_diplomatic_relationship](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1058)|`propose_diplomatic_action(action=action_insult/action_make_rival/action_end_rivalry)`|按本节条件复核|
|[end_diplomatic_agreement](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1071)|`propose_diplomatic_action(action=action_break_research_agreement/action_break_defensive_pact/action_break_non_aggression_pact/action_break_commercial_pact/action_break_migration_pact/action_break_guarantee/action_recall_embassy)`|按本节条件复核|
|[propose_diplomatic_action](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L903)|`propose_diplomatic_action(action=action_form_research_agreement/action_form_defensive_pact/action_form_non_aggression_pact/action_form_commercial_pact/action_form_migration_pact/action_guarantee_independence/action_open_borders/action_close_borders/action_embassy)`|按本节条件复核|
|[respond_to_diplomatic_action](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L837)|`respond_diplomatic_offer(accept=true/false)`|核对 actor_id、完整十进制 proposal_id 和当前条款。|
|[change_ideological_rivalry](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1027)†|`propose_diplomatic_action(action=action_declare_ideological_rival/action_end_ideological_rivalry)`|按本节条件复核|
|[change_imperial_council](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1017)†|`propose_diplomatic_action(action=action_add_imperial_council_member/action_remove_imperial_council_member)`|按本节条件复核|
|[change_pre_ftl_enlightenment](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1025)†|`propose_diplomatic_action(action=action_societal_enlightenment/action_stop_societal_enlightenment/action_stratified_technological_enlightenment/action_stop_stratified_technological_enlightenment/action_open_technological_enlightenment/action_stop_open_technological_enlightenment)`|按本节条件复核|
|[change_pre_ftl_trade](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1023)†|`propose_diplomatic_action(action=action_pre_ftl_trade/action_stop_pre_ftl_trade)`|按本节条件复核|
|[change_secret_fealty](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1035)†|`propose_diplomatic_action(action=action_pledge_secret_fealty/action_propose_secret_fealty/action_propose_to_break_secret_fealty/action_break_secret_fealty)`|按本节条件复核|
|[change_waystation_pact](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1015)†|`propose_diplomatic_action(action=action_form_waystation_pact/action_break_waystation_pact)`|按本节条件复核|
|[invite_adopt_ideology](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1030)†|`propose_diplomatic_action(action=action_invite_adopt_ideology)`|按本节条件复核|
|[request_imperium_membership](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1019)†|`propose_diplomatic_action(action=action_ask_to_join_galactic_empire)`|按本节条件复核|
|[reveal_presence](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1021)†|`propose_diplomatic_action(action=action_reveal_presence)`|按本节条件复核|

### 本国与接触方的双向交易

读取 `get_diplomatic_actions`、`get_diplomatic_offers`、`get_diplomacy`。按 give 与 receive 逐类取合法条目，完整草案或当前 deal_id 精确报价。双方资源和身份分开。查全量条款和实际意愿，长期给付按发生期核，不能以交易意愿代替实际支付。核收到的提案、有效协议、撤销和原条款对应的物资或对象变化。

本地核对 [diplomatic_trade.inc](../../bridge/src/domains/diplomatic_trade.inc)、[diplomatic_trade_clause.inc](../../bridge/src/domains/diplomatic_trade_clause.inc)、[diplomatic_cancellation.inc](../../bridge/src/domains/diplomatic_cancellation.inc)、[diplomatic_trade_receipt.hpp](../../bridge/include/domains/diplomatic_trade_receipt.hpp)。

|上游行为|本地请求|范围、复现场景和取舍|
|---|---|---|
|[cancel_trade_deal](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1055)†|`propose_diplomatic_action(action=action_cancel_trade_deal)`|从 trade_deals 精确选择双方与 deal_id。|
|[offer_trade_deal](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1053)†|`propose_diplomatic_action(action=action_offer_trade_deal)`|按原生可选项目组合，先查完整草案和分页条款。|

### 本国现有附属关系或已接触谈判对象

读取 `get_diplomacy`、`get_diplomatic_actions`、`get_diplomatic_offers`。核对宗主方向、现行 agreement_id、预设、条款键及对方。长条款须走完 terms_offset。按完整协议草案查原生条件、费用和接受意愿，资源转移比例与立即扣费分开。核提议送达、答复、协议实际生效与对应条款，整合进度单独复查。

本地核对 [diplomatic_agreement.inc](../../bridge/src/domains/diplomatic_agreement.inc)、[diplomatic_details.inc](../../bridge/src/domains/diplomatic_details.inc)、[subject_details.hpp](../../bridge/include/domains/subject_details.hpp)。

|上游行为|本地请求|范围、复现场景和取舍|
|---|---|---|
|[change_subject_relationship](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L972)|`propose_diplomatic_action(action=action_release_subject/action_ask_to_be_released_subject)`|按本节条件复核|
|[negotiate_subject_agreement](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L942)|`propose_diplomatic_action(action=action_negotiate_existing_agreement)`|取现约原始 ID 与精确变更条款，复查外交及表决权。|
|[propose_subject_agreement](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L957)|`propose_diplomatic_action(action=action_demand_subjugation/action_ask_to_become_subjugated)`|按初始条款和角色选择方向。|
|[change_subject_integration](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1038)†|`propose_diplomatic_action(action=action_integrate_subject/action_cancel_subject_integration)`|按本节条件复核|
|[support_subject_independence](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1032)†|`propose_diplomatic_action(action=action_support_independence/action_break_support)`|按本节条件复核|

### 本国联邦资格、成员、主席或外部候选

读取 `get_diplomacy`、`get_diplomatic_actions`、`get_diplomatic_offers`。检查成员身份、主席、可用类型、法律、受附庸协议限制的投票权和原提案。按实际邀请或投票候选核条件和费用，不从提案存在推断通过。区分邀请送达、申请、成员投票、决议结果与最终成员或法律。

本地核对 [diplomatic_type.inc](../../bridge/src/domains/diplomatic_type.inc)、[diplomatic_federation.inc](../../bridge/src/domains/diplomatic_federation.inc)、[diplomatic_votes.inc](../../bridge/src/domains/diplomatic_votes.inc)、[diplomatic_inbox.cpp](../../bridge/src/domains/diplomatic_inbox.cpp)。

|上游行为|本地请求|范围、复现场景和取舍|
|---|---|---|
|[change_federation_association](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L987)|`propose_diplomatic_action(action=action_offer_federation_association_status/action_end_federation_association_status/action_ask_for_federation_association_status/action_revoke_federation_association_status)`|按本节条件复核|
|[create_federation](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L386)|`propose_diplomatic_action(action=action_invite_to_federation)`|无现有联邦，指定 type_key 和字面名称的 federation 草案。|
|[invite_to_federation](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L390)|`propose_diplomatic_action(action=action_invite_to_federation)`|已有联邦使用空 federation 草案，不替换类型或名称。|
|[join_federation](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L387)|`propose_diplomatic_action(action=action_ask_to_join_federation)`|按本节条件复核|
|[kick_from_federation](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L392)|`propose_diplomatic_action(action=action_kick_from_federation)`|按本节条件复核|
|[leave_federation](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L391)|`propose_diplomatic_action(action=action_leave_federation)`|按本节条件复核|
|[propose_federation_law](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L394)|`propose_diplomatic_action(action=action_vote_for_federation_law)`|目标为本届主席，核 law_key。回执只代表提请表决。|
|[vote_on_diplomatic_action](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L847)|`respond_diplomatic_offer(federation_vote=true)`|从 federation_votes 取提案发起人及十进制 ID。|
|[ask_to_leave_federation](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1013)†|`propose_diplomatic_action(action=action_ask_to_leave_federation)`|按本节条件复核|

### 本国在银河共同体的成员资格、提案和会期

读取 `get_diplomacy`。resolutions=true，核对公开决议键、提案 ID、当前会期、成员权限和可用人情。按当期报价核影响力、已用人情和可再借票额度。复查提案是否登记、撤销、冻结或被否决。表决须核自身票和关联票，最终通过另查。

本地核对 [galactic_orders.cpp](../../bridge/src/domains/galactic_orders.cpp)、[galactic_price.inc](../../bridge/src/domains/galactic_price.inc)、[galactic_receipts.inc](../../bridge/src/domains/galactic_receipts.inc)、[galactic_favors.inc](../../bridge/src/domains/galactic_favors.inc)、[p0_vote.inc](../../bridge/src/core/p0_vote.inc)。

|上游行为|本地请求|范围、复现场景和取舍|
|---|---|---|
|[borrow_galactic_diplomatic_weight](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L873)|`set_domain_control(action=borrow_diplo_weight_for_resolution)`|按本节条件复核|
|[cast_galactic_vote](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L857)|`set_domain_control(vote=support/oppose/abstain, action=cast_vote)`|联机须有 cast_vote 单项授权，复核表决权和他方原票。|
|[freeze_galactic_proposal](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L870)|`set_domain_control(action=freeze_proposed_resolution)`|按本节条件复核|
|[join_galactic_community](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L918)|`set_domain_control(action=join_community)`|按本节条件复核|
|[leave_galactic_community](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L930)|`set_domain_control(action=leave_community)`|按本节条件复核|
|[propose_galactic_resolution](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L388)|`set_domain_control(action=propose_resolution)`|按本节条件复核|
|[set_galactic_proposal_stance](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L879)|`set_domain_control(action=support_proposed_resolution)`<br>`set_domain_control(action=oppose_proposed_resolution)`<br>`set_domain_control(action=remove_support_for_proposed_resolution)`|仅处理未进入会期的提案立场。|
|[veto_galactic_proposal](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L876)|`set_domain_control(action=veto_resolution)`|按本节条件复核|
|[withdraw_galactic_proposal](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L891)|`set_domain_control(action=withdraw_proposed_resolution)`|按本节条件复核|
|[end_senate_session](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L867)†|`set_domain_control(action=end_senate_session)`|按本节条件复核|

### 本国可见间谍网、可派特使及本国行动

读取 `get_leaders`、`get_diplomacy`。按 network_id 重查 operation_options，目标、行动键、资产 ID 和 auto_accept 同时绑定。用原生目标报价和条件，不从渗透度猜价格，不能借预览读取他国私有网。派遣与建网分步。核行动创建、资产占用、设置、取消和归还。行动结局另读关联事件。

本地核对 [spy_options.inc](../../bridge/src/domains/spy_options.inc)、[spy_selection.inc](../../bridge/src/domains/spy_selection.inc)、[spy_orders.cpp](../../bridge/src/domains/spy_orders.cpp)、[spy_receipt.inc](../../bridge/src/domains/spy_receipt.inc)、[spy_event.inc](../../bridge/src/domains/spy_event.inc)、[leader_orders_envoy.inc](../../bridge/src/domains/leader_orders_envoy.inc)。

|上游行为|本地请求|范围、复现场景和取舍|
|---|---|---|
|[establish_spy_network](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L213)|`set_domain_control(task=spy_network, action=assign_envoy)`|核目标国和特使身份。|
|[gather_spy_network_information](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L215)|`set_domain_control(action=start_spy_operation)`|只选目标的情报收集行动，创建成功不代表获取情报。|
|[set_espionage_operation_auto_accept](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L219)|`set_domain_control(action=set_spy_operation_auto_accept)`|按本节条件复核|
|[cancel_spy_network_operation](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L217)†|`set_domain_control(action=cancel_spy_operation)`|按本节条件复核|

### 本国可见遗珍、文物与星界行动

读取 `get_government`。按 relics、discoveries 读取对应键、冷却、有效性及需要的具体目标。按原生候选核资源及冷却，没有确定报价时不按零计算。按原单复核激活、冷却、资源变化及可见后续效果。

本地核对 [relics.cpp](../../bridge/src/domains/relics.cpp)、[discoveries.cpp](../../bridge/src/domains/discoveries.cpp)、[empire_choice_menu.inc](../../bridge/src/domains/empire_choice_menu.inc)。

|上游行为|本地请求|范围、复现场景和取舍|
|---|---|---|
|[activate_relic](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1188)|`set_domain_control(action=activate_relic)`|按本节条件复核|
|[artifact_action](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1189)|`set_domain_control(action=activate_artifact_action)`|按本节条件复核|
|[activate_accord](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1191)†|无等价写入|P2 关系专属协定受目标和资格约束，普通文物行动无法定位。当前未验证对应关系及费用，不能混用文物或外交协定键。|
|[activate_astral_action](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1190)†|`set_domain_control(action=activate_astral_action)`|按本节条件复核|

### 本国意识形态及信条槽

读取 `get_government`。empire_choices=ideology 或 tenets，核 ideology_id、行动键、槽号、旧索引和可见性。查当期原生费用、运行状态和重抽条件。区分过程启动、取消和真正采纳或放弃。信条需复查对应槽。

本地核对 [empire_choice_menu.inc](../../bridge/src/domains/empire_choice_menu.inc)、[empire_choice_execution.inc](../../bridge/src/domains/empire_choice_execution.inc)、[empire_choices.cpp](../../bridge/src/domains/empire_choices.cpp)。

|上游行为|本地请求|范围、复现场景和取舍|
|---|---|---|
|[abandon_ideology](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1750)†|`set_domain_control(action_key=action_abandon_ideology, action=ideology_action)`|按本节条件复核|
|[adopt_ideology](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1736)†|`set_domain_control(action_key=action_adopt_ideology, action=ideology_action)`|按本节条件复核|
|[cancel_ideology_action](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1792)†|`set_domain_control(action=cancel_ideology_action)`|按本节条件复核|
|[rename_ideology](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1806)†|无等价写入|P3 同名、翻译键和字面量可能绑定不同对象，影响后续按名称定位。按完整 ID 读取相关上下文。没有 ideology 名称写回及多语言一致性证明，设计新名称接口限新设计。|
|[reroll_ideology_tenets](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1778)†|`set_domain_control(action=reroll_tenets)`|按本节条件复核|
|[select_ideology_tenet](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1764)†|`set_domain_control(action=select_active_tenet)`|按本节条件复核|

### 本国档案馆且仅限己方交易菜单

读取 `get_diplomatic_actions`。接触方 action_offer_trade_deal、trade_clause=specimens、trade_side=give。own_exhibit 仅在本国唯一归属、未复用的展位上显示。只验证交易草案可选性。档案馆内部出售、移动、解锁和自动购买均无本地可靠报价。可核 location、activated 和 own_specimen_auto_buy。对方不扩展。没有任何内政展品操作的完成回执。

本地核对 [diplomatic_trade_specimens.inc](../../bridge/src/domains/diplomatic_trade_specimens.inc)、[diplomatic_terms.hpp](../../bridge/include/domains/diplomatic_terms.hpp)、[empire_settings.hpp](../../bridge/include/domains/empire_settings.hpp)。

|上游行为|本地请求|范围、复现场景和取舍|
|---|---|---|
|[configure_auto_buy](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1379)|无等价写入|P2 长期自动采购会改变后续预算。新增己方交易页开关只读。未核持续规则及实际购买扣费。|
|[configure_auto_culling](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1381)|无等价写入|P2 按类别自动淘汰可能丢失稀有标本。缺少全档案、类别优先级和具体淘汰清单，不根据交易子集改规则。|
|[display_specimen](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1220)|无等价写入|P2 多份同种标本可能指向不同展位，选错会移动其他物品。补充自有展位 ID 与库存或陈列位置。重复定义回未知，缺少目标排他性及移动后全量对账。|
|[sell_specimen](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1216)|无等价写入|P2 对外交易提案可能被拒绝，不能当成即时变现。可另行生成明确的外交草案，缺少档案馆内售出报价和资产消失证明。|
|[store_specimen](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1218)|无等价写入|P2 多份同种标本可能指向不同展位，选错会移动其他物品。补充自有展位 ID 与库存或陈列位置。重复定义回未知，缺少目标排他性及移动后全量对账。|
|[toggle_exhibit](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1214)|无等价写入|P2 已有展位启用与未解锁槽位费用不同，空槽没有可交易定义。新增已核展位启用状态。不能据此断言可解锁或能更改激活状态。|
|[unlock_exhibit](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/product_actions.py#L1212)|无等价写入|P2 已有展位启用与未解锁槽位费用不同，空槽没有可交易定义。新增已核展位启用状态。不能据此断言可解锁或能更改激活状态。|

### 本国殖民地与可见星域

读取 `get_colonies`、`get_planets`、`get_star_systems`。按当前领土、实际殖民地 ID 和所有权复查。无星区行政变更的已核命令价格。只能核现有归属。未认证行政边界变化。

本地核对 [colony_resolver.cpp](../../bridge/src/domains/colony_resolver.cpp)、[space.cpp](../../bridge/src/domains/space.cpp)。

|上游行为|本地请求|范围、复现场景和取舍|
|---|---|---|
|[add_planet_to_sector](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/governance_local_t378_targets.py#L19)†|无等价写入|P2 星区变动可改变其他星球的行政归属和总督作用范围。只能逐殖民地管理。缺少星区级边界、成员和费用的整体回读。|
|[create_sector](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/governance_local_t378_targets.py#L18)†|无等价写入|P2 星区变动可改变其他星球的行政归属和总督作用范围。只能逐殖民地管理。缺少星区级边界、成员和费用的整体回读。|
|[delete_sector](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/governance_local_t378_targets.py#L23)†|无等价写入|P2 星区变动可改变其他星球的行政归属和总督作用范围。只能逐殖民地管理。缺少星区级边界、成员和费用的整体回读。|
|[move_capital](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/governance_local_t378_targets.py#L24)†|无等价写入|P2 在占领或迁都时混淆帝国首都和星区首府将影响多个殖民地。目标同时需要首府类型和新旧归属双向证据。现有定位和总督任免不能替代。|
|[move_sector_capital](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/governance_local_t378_targets.py#L22)†|无等价写入|P2 在占领或迁都时混淆帝国首都和星区首府将影响多个殖民地。目标同时需要首府类型和新旧归属双向证据。现有定位和总督任免不能替代。|
|[remove_planet_from_sector](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/governance_local_t378_targets.py#L20)†|无等价写入|P2 星区变动可改变其他星球的行政归属和总督作用范围。只能逐殖民地管理。缺少星区级边界、成员和费用的整体回读。|
|[rename_sector](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/identity_actions_t378_targets.py#L20)†|无等价写入|P3 同名、翻译键和字面量可能绑定不同对象，影响后续按名称定位。按完整 ID 读取相关上下文。没有 sector 名称写回及多语言一致性证明，设计新名称接口限新设计。|
|[set_sector_auto_expand](https://github.com/V2t-Nostalgia/OGAS/blob/f26e319453d10a42984ea1e85dbefbd1aba68e4b/src/iag/stellaris/execution/governance_local_t378_targets.py#L21)†|无等价写入|P2 星区变动可改变其他星球的行政归属和总督作用范围。只能逐殖民地管理。缺少星区级边界、成员和费用的整体回读。|
