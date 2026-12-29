# 建造行为与性能基线

两仓同步使用最新基线标签 `building-p10`。标签用于筛选变动范围，日常开发与依赖锁以各自的 `main` 和 [dependencies.yaml](../dependencies.yaml) 为准。评估时固定种子、平台与输入，在独立目录保存两轮结果。

## 行为对照

沿用 [建造用例](journey_building.py) 和原有端内断言。先验收每个场景，再写入该场景的 JSON。跨轮比较检查下列可观察结果。

| 场景 | 应保持的结果 |
|---|---|
| `UnifiedGUI`、`PlacementInput`、`ContinuousPlacement`、`BatchPlacement` | 建造栏、切材、预览与确认手势沿用原断言。按修订核对构件、相对位置、形状、支撑和计费，保留跳过原因与缺料信息 |
| `StockHouse`、`StockHouseFull`、`StockHouseCraft` | 接力施工和实际加工结果一致。整屋检查 14 件窗框、进门、上楼、返回。拆补门楣后总记录数依次为 265、265、266 |
| `StockGroup128`、`StockGroup129`、`StockGroup` | 覆盖分页边界、嵌套组、原位重编组和库存结算。连接归属、附加支撑和组路径纳入离散摘要 |
| `StockEdit`、`StockFall`、`BuildingServer` | 核对截短保留端、伤损、计费返料、断口、逐轮失稳与脱落组。保留原有承载、接地、几何、冲突、失败及副本验收 |
| `UnifiedRace` | 按胜负检查抢建只成交一次、重放、同号异参、过期请求和恢复。允许两名玩家交换胜负，专服拒绝施工时库存摘要必须不变 |

[采样实现](../Source/GalaxyHavenGameplay/Private/Building/GHBuildBaseline.cpp)记录实际进入专服裁决的请求。库存摘要覆盖版本、建材、背包和返料余数。计划摘要含费用、返还、复用和跳过信息。相同操作号的重复回执沿用原竞建检查。联机各端在同一轮对同一修订的离散和姿态摘要必须一致。跨轮严格比较离散状态、裁决结果、计划、库存和收据。世界姿态差异单列提示，需复核落点与朝向，不能仅凭退出码判定几何完全一致。

## 采样范围与读数

常规基线采样要求启用开发自动化并传入 `-GHBuildBaseline`。第 9、10 节的体素和支撑对照使用独立开关。普通运行不写基线，不改请求和复制字段。

- [固定结构矩阵](../Source/GalaxyHavenGameplay/Private/Tests/GHSupportGraphTest.cpp)保留 27 组行为对照，P6 增加 9 组同基准历史采样。100、1,000、10,000 条记录分别截短、补柱和撤去唯一地锚。`unrelated` 增加远处独立件，`history` 增加其他基准的删除记录，`floor_history` 增加本基准的删除记录。这三类求解范围应为 8 件，补柱为 9 件。`connected` 接入同一承载平台，按实际连通规模扩展。万件现场直接构造为算法输入，单批联机上限不变。
- [切削矩阵](../Source/GalaxyHavenGameplay/Private/Tests/GHStockGeometryTest.cpp)共 4 组。同一根 4 m 方材开槽 1、8、16 次，另测一次贯穿切断。计时含切削和最终连通判断，核对剩余体积、连通性和重复切削不变性。余盒数单列，便于后续比较几何表示。
- 两组矩阵均单列首次，预热 3 次，分别取 20、40 个稳定样本。联机按进程、阶段、动作、模式和结果分组，裁决、应用与回执另分修订号。联机首样同时计入本组统计，`n=1` 仅表示单次耗时。比较多个独立轮次时同时查看样本数、中位数、P95 与最大值。
- `preview` 为通过基本就绪检查后的施工试算，`result=-1` 表示未裁决。`authority` 包含专服内部复算。`reply` 从本机发请求到首条回执，副本安装可能另行发生。`replica` 从收齐页后开始，`validate_ms` 和 `install_ms` 分开记录。总耗时还可能包含追踪和日志成本。
- `copy_ms`、`contacts_ms`、`structure_ms`、`commit_ms` 等区间可嵌套，不能相加推算总时间。`scanned` 是遍历次数，`nodes`、`edges` 是一次操作内各次构图累计，`rounds` 仅计发生变化的轮次。`copy_bytes` 按已采样路径的构件本体计，未计动态数组。`peak_visible_bytes` 为样本结束时可见数组容量的最大值。`process_peak_rss` 来自已有客户端帧统计，含整个进程。
- 分开累计增量与快照页数和净载荷，排除修订 0 空快照。加 `--build-traffic` 另报引擎记录的 RPC 字节数，两轮需保持相同开关。保留既有组合展开、分页、解码及千件性能记录。P7 增加现场网格、碰撞体创建、注册、启用和外观回调计时。注册耗时已包含在创建耗时内。

## 复杂组合建造

**已实现，待统一验证。** 本阶段调整 GalaxyHaven 的试算、索引和提交。GameTools 的组合规则、接触几何和承载求解器沿用 P9。

- [结构复核](../Source/GalaxyHavenGameplay/Private/Building/GHConstructionPlan.cpp)按槽位借用现场、前组已报价件和本组。试写使用独立变更表。普通拖建剔除孤岛后重新试写，蓝图仍整组通过才报价。缺料保留前组，超载拒绝整笔。拆改仍先找齐原连接两侧，再排除撤下件。
- [查重和补边](../Source/GalaxyHavenGameplay/Private/Building/GHBuildValidation.cpp)复用新件包围盒筛出的邻件。保留输入校验、组内查重、显式支点检查与接头补全的顺序。移位可能复用编号，按完整影响域复核旧引用。[提交](../Source/GalaxyHavenGameplay/Private/Building/GHConstructionCommit.cpp)直接接管新增数组，混合改建先暂存旧件。碰撞体就绪后才扣料，失败不发布。
- [基准索引](../Source/GalaxyHavenGameplay/Private/Building/GHBuildingGrid.cpp)只展开固定件和仍被固定上件引用的下件。断边仍双向扩展。换基准和断口裁剪保留完整历史。超大查询遍历已占用格，按原槽位排序。索引维护增加内存和更新成本，无索引的临时模型仍可整表扫描。

### 对照口径

| 计数 | 含义 |
|---|---|
| `batch_checks`、`batch_members`、`batch_prior` | 复核次数、复核中已有成员累计数、其中来自前组的成员数 |
| `batch_nearby` | 进入局部检查的已有成员数，移位时包含完整复核范围 |
| `batch_existing`、`batch_accepted`、`batch_new` | 试算中实际首次复制的现场件、前组件和本组件。前两项可与 P9 的旧件复制量对照 |
| `floor_visits`、`floor_removed` | 按基准实际访问和其中已拆的次数。对照 `floor_history` 的 8 个固定件及 9,992 条无引用记录，另查仍有引用的历史下件 |

前组累计复制量受实际改写的成员数影响。若每组都连入同一结构，第 11 节的累计规模仍可能出现在成员遍历、排序、建图和分载中。分开看 `copy_ms`、`contacts_ms`、`graph_ms`、`solve_ms` 与整笔耗时。首写复制可发生在补边期间，这些时间有重叠。

### 固定输入采样

仅在组合基线中等待首端落地再启动观察端。首轮从真实选址记录相机位置和射线，重放轮沿用同一输入，重新获取当轮蓝图句柄、现场版本和库存。落点失效时报告失败。每次额外预览沿法线叠建 2、4、8 组，记录接受分区、拒绝、缺料和分层耗时。专服仍只接收原来的单组放置和原地重编组。追加预览只测客户端，不能据此推断多组专服提交耗时。

~~~powershell
python3.14 -B Tests/verify_journey.py --quick --build-baseline Saved/BuildingBaselines/P10-input StockGroup StockGroup128 StockGroup129
python3.14 -B Tests/verify_journey.py --quick --build-baseline Saved/BuildingBaselines/P10-A --build-replay Saved/BuildingBaselines/P10-input
python3.14 -B Tests/verify_journey.py --quick --build-baseline Saved/BuildingBaselines/P10-B --build-replay Saved/BuildingBaselines/P10-input
python3.14 -B Tests/building_baseline.py Saved/BuildingBaselines/P10-A Saved/BuildingBaselines/P10-B
~~~

按同一份射线比较重放轮。各档均须实际复核前组成员，重放轮的报价摘要、分组结果和跨轮姿态均需一致。首次选址、常规界面流程和重放分开统计。P9 标签未含射线采样，跨版本重放需使用相同的采集代码。另对照前组支撑、部分复用、重叠拒绝、缺料中止、同编号移位、扣料失败回滚和双端修订收敛。

## 分级验证与进程复用

本阶段只调整测试调度和对照方式。调度规则见 [journey_plan.py](journey_plan.py)，已有执行结果见[建造联测](BuildingVerification.md)。使用第 5 节的环境设置，在 GalaxyHaven 根目录执行。修改 UE 源码后先构建对应的 Editor。

| 级别 | 建造覆盖 | 未筛选时的调度 |
| --- | --- | --- |
| L0 | GameTools 的 Building、Destruction、Math、Voxel | 一次增量构建和所选组件的 CTest |
| L1 | `BuildingServer` 的 26 项规则 | 一次专服启动 |
| L2 | L1、单次和批量放置、128 和 129 件组合、编辑 | 六个场景，默认四次会话 |
| L3 | `BuildingServer`、13 个基线联机场景、`HomeReopen` 和 `BridgeWorkshop` | 16 次独立会话，`--build-baseline` 只采集 14 个基线场景 |

~~~powershell
python Tests/verify_journey.py --suite building --level 2 --plan
python Tests/verify_journey.py --suite building --level 3 --plan
python Tests/verify_journey.py --suite building --level 2 --changed-since building-p10 --plan
python Tests/verify_journey.py --suite building --level 2 --no-reuse
python Tests/verify_journey.py --suite building --level 2
~~~

L0 只读取 GameTools 的标签和组件改动。L1、L2 通过两仓同名标签检查关联改动。仅改可识别的客户端私有实现时，L2 选择核心联机。共享接口和无法归类的源码改动保留本级全部用例。无匹配、未复测和中断均不能计入通过数。

单客户端的 `PlacementInput`、`ContinuousPlacement`、`BatchPlacement` 可共用进程，双客户端的三个 `StockGroup` 场景可共用另一组。按名称显式选择时加 `--reuse` 才会合并相邻场景。每个场景要求所有客户端自动化成功、队列排空并通过原有业务核对。然后专服重建世界，客户端重连后执行下一项。各端日志按字节位置分段，上一场的回执不能充当下一场的证据。同组任一场失败立即停止该组。

### 只复测部分场景

已有完整基准时只采集需要复测的部分，使用新的目录。基线、射线重放、流量和延迟采集都独立启动，避免混用进程峰值和预热后的缓存。以下两轮使用相同的快速启动和流量开关。

~~~powershell
python Tests/verify_journey.py --suite building --level 3 --build-traffic --build-baseline Saved/BuildingBaselines/P11-full
python Tests/verify_journey.py --quick --build-traffic --build-baseline Saved/BuildingBaselines/P11-core BuildingServer StockGroup StockEdit
python Tests/building_baseline.py Saved/BuildingBaselines/P11-full Saved/BuildingBaselines/P11-core --subset
~~~

默认要求两轮场景集合完全相同。`--subset` 先分别检查两轮是否完成各自声明的采集，再按本轮实测场景取对照，并列出未复测项。仍须核对运行条件、重放输入、行为和启用的对照覆盖。不能把中断的全量采集当作子集。

统一验证时在相同构建、机器和场景下交替运行 L2 的独立与复用模式，比较各场业务结果、总耗时和启动次数。额外核对双端重连、接头或回执残留、队列超时、拒绝错误基准及中断清理。P8 至 P10 的算法和玩家操作对照继续使用独立会话。
