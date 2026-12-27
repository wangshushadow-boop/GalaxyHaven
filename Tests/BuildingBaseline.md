# 建造框架 P0 行为与性能基线

**状态**　两仓已用本地标签固定 P0 和 P1，P2 沿用同一采集入口。整体完成后统一构建、测试和采样。本页数值均来自既有日志，三个阶段尚无同机对照结果。操作、计费、承载、同步协议和单批 2,048 件限制均沿用原规则。

## 1. 先看哪里慢

**首次放置整屋，先查客户端应用。** 两次 265 件首放中，单个客户端应用花费 38.08～43.42 ms，专服裁决花费 24.30～24.54 ms。按目标 60 FPS 换算，一帧有 16.67 ms 的时间预算，任一端的这一段同步工作都值得单独调查。两端并行，不能把两台客户端的时间相加，也不能据此推算实际帧率或完整操作延迟。

**局部改建，先查与本次改动无关的工作。** 同一栋屋拆补一件时，专服仍用 3.54～3.78 ms，客户端用 1.65～2.10 ms。现有代码中有按现场总记录数复制和扫描的路径。用固定八件局部结构、增加无关件和删除记录的试验，可以判定它们对延迟的贡献。

**大规模失稳，单独看真实传播。** 千件历史样本中，整片失锚的 P95 约为局部截短的 29 倍，求解范围也从 8 件增至 1,024 件。这是不同操作和不同范围的对照。不能把差值全归给承载算法，也不能用限制传播范围来换取时间。暂时没有证据支持优先替换 GameTools 求解器或全面体素化。

### 已有联机记录

以下为本机 Win64 Development 历史日志的单次调用时间，单位 ms。`authority` 为专服复核到提交，`replica` 为客户端收齐页面后的应用。未计入前面的网络排队和逐页解码。每行是一次修订，样本不足以估计稳定 P95。

| 日期和场景 | 修订及操作 | 专服 | 客户端 1 | 客户端 2 |
|---|---|---:|---:|---:|
| 12-26 整屋 A | 1，首次放置 265 件 | 24.5429 | 38.0822 | 40.7209 |
| 12-26 整屋 B | 1，首次放置 265 件 | 24.3029 | 43.4201 | 42.7473 |
| 同一整屋 B | 2，拆门楣，保留删除记录 | 3.5417 | 1.6460 | 1.7267 |
| 同一整屋 B | 3，补门楣，新增一条记录 | 3.7808 | 1.9546 | 2.0962 |
| 12-27 组合 | 1，首次放置 144 件 | 9.5991 | 17.0070 | 15.3639 |
| 同一组合 | 2，原位重编组 | 1.9529 | 1.7359 | 1.7539 |

144 件组合首放每个客户端接收两页，净载荷为 1,921 + 451 字节，双端共 4,744 字节。重编组沿用已有现场，工作内容与首放不同。小载荷也可能对应高昂的现场安装成本，需分开观察字节数、回执等待和应用耗时。

来源为 2026 年 `Saved/Logs` 下的 `P01-StockHouseFull-qtkxlj0y`、`P01-StockHouseFull-8e1echf8`、`P01-StockGroup-d6401u8o`，按顺序读取各自的 `Server.log`、`Client1.log`、`Client2.log` 中的 `StockPerf` 和建筑分页记录。日志早于本次接入，未将这些数据冒充同版本对照组。

### 已有结构记录

2026-12-27 的 `P01-BuildingServer-7l5io9qc/Server.log`。原 `StockPerf` 从 1,024 件起步，预热 3 次，采样 20 次。包含试算表复制，不含完整 UE 现场提交、网络和客户端安装。

| 操作 | 求解范围 | 中位数 ms | P95 ms | 可见数组峰值 B |
|---|---:|---:|---:|---:|
| 截短一件 | 8 | 0.0830 | 0.0849 | 409,616 |
| 补柱并更新梁 | 9 | 0.0923 | 0.1260 | 580,416 |
| 整片失锚 | 1,024 | 2.2397 | 2.4438 | 414,236 |

原补柱样本逐次追加，结束时为 1,044 件。新增矩阵每次从相同输入重新开始，两个系列分开保留。另有 256 件接面重建 P95 0.3154 ms，1,024 件组合展开和解码 P95 分别为 1.1483、0.5288 ms。输入和计时边界各异，不能从整屋耗时中直接扣除这些数值。

## 2. 后续如何定位瓶颈

以总记录数 N、真实变更件数 K、求解节点 V 和边 E 分别观察。先固定 K 和局部几何，再分别改变 N 或 V。下表的源码事实可以静态确认，耗时占比需等同版本采样。

| 关注点 | P0 执行路径 | 统一采样后的决策依据 |
|---|---|---|
| 首放与增量 | [副本校验](../Source/GalaxyHavenGameplay/Private/Building/GHBuildingReplica.cpp)会构造构件表并复核引用。[副本应用](../Source/GalaxyHavenGameplay/Private/Building/GHBuildingSnapshot.cpp)随后更新现场、索引、碰撞及残件 | 若首放 `install_ms` 占主导，继续拆分碰撞与场景更新。若单件增量的 `validate_ms` 和 `copied` 随 N 增长，优先处理校验工作集，保留失败原子性 |
| 试算与提交 | [施工提交](../Source/GalaxyHavenGameplay/Private/Building/GHConstructionCommit.cpp)有整表试算。[组合裁决](../Source/GalaxyHavenGameplay/Private/Building/GHBlueprintDecision.cpp)有分组复算 | 对照 `copy_ms`、`copied` 和 `commit_ms`。当 K 固定且 N 增大仍出现稳定的线性复制成本，P1 优先让试算只覆盖变更件与必要邻居 |
| 接触更新 | [接触索引](../Source/GalaxyHavenGameplay/Private/Building/GHSupportIndex.cpp)在局部更新时仍遍历记录并寻找旧引用 | 固定局部接头数，比较 `scanned`、`old_pairs`、`pairs` 和 `contacts_ms`。若扫描随 N 增长而候选稳定，优先缩小查找范围 |
| 承载与连锁 | [结构结算](../Source/GalaxyHavenGameplay/Private/Building/GHBuildingSupport.cpp)构图并调用 GameTools，失稳可能多轮传播 | 先核对断边、脱落组和地锚。只有同一连通结构的 `nodes`、`edges`、`rounds` 与 `structure_ms` 一起增长，才进一步区分构图和求解成本 |
| 网络与预览 | [请求及回执](../Source/GalaxyHavenGameplay/Private/Building/GHBuildRequest.cpp)和[预览](../Source/GalaxyHavenGameplay/Private/Building/GHConstructionPreview.cpp)分别计时 | 按相同动作、修订和延迟条件比较。如果等待变长而专服和副本时间平稳，再看页数、快照恢复和引擎调度。若反复预览本身昂贵，再排查重复展开 |

## 3. 行为对照

沿用 [建造用例](journey_building.py) 和原有端内断言。先验收每个场景，再写入该场景的 JSON。跨轮比较检查下列可观察结果。

| 场景 | 应保持的结果 |
|---|---|
| `UnifiedGUI`、`PlacementInput`、`ContinuousPlacement`、`BatchPlacement` | 建造栏、切材、预览与确认手势沿用原断言。按修订核对构件、相对位置、形状、支撑和计费，保留跳过原因与缺料信息 |
| `StockHouse`、`StockHouseFull`、`StockHouseCraft` | 接力施工和实际加工结果一致。整屋检查 14 件窗框、进门、上楼、返回。拆补门楣后总记录数依次为 265、265、266 |
| `StockGroup128`、`StockGroup129`、`StockGroup` | 覆盖分页边界、嵌套组、原位重编组和库存结算。连接归属、附加支撑和组路径纳入离散摘要 |
| `StockEdit`、`StockFall`、`BuildingServer` | 核对截短保留端、伤损、计费返料、断口、逐轮失稳与脱落组。保留原有承载、接地、几何、冲突、失败及副本验收 |
| `UnifiedRace` | 按胜负检查抢建只成交一次、重放、同号异参、过期请求和恢复。允许两名玩家交换胜负，专服拒绝施工时库存摘要必须不变 |

[采样实现](../Source/GalaxyHavenGameplay/Private/Building/GHBuildBaseline.cpp)记录实际进入专服裁决的请求。库存摘要覆盖版本、建材、背包和返料余数。计划摘要含费用、返还、复用和跳过信息。相同操作号的重复回执沿用原竞建检查。联机各端在同一轮对同一修订的离散和姿态摘要必须一致。跨轮严格比较离散状态、裁决结果、计划、库存和收据。世界姿态差异单列提示，需复核落点与朝向，不能仅凭退出码判定几何完全一致。

## 4. 采样范围与读数

只有启用开发自动化且传入 `-GHBuildBaseline` 时才输出新增采样。普通运行不写基线，不改请求和复制字段。

- [固定结构矩阵](../Source/GalaxyHavenGameplay/Private/Tests/GHSupportGraphTest.cpp)共 27 组。100、1,000、10,000 条记录各用三种布局，分别截短、补柱和撤去唯一地锚。`unrelated` 增加远处独立件，`history` 增加删除记录，`connected` 接入同一承载平台。前两类求解范围应为 8 件，补柱为 9 件。后一类按实际连通规模扩展。万件现场直接构造为算法输入，未把万件当一笔联机施工。
- [切削矩阵](../Source/GalaxyHavenGameplay/Private/Tests/GHStockGeometryTest.cpp)共 4 组。同一根 4 m 方材开槽 1、8、16 次，另测一次贯穿切断。计时含切削和最终连通判断，核对剩余体积、连通性和重复切削不变性。余盒数单列，便于后续比较几何表示。
- 两组矩阵均单列首次，预热 3 次，分别取 20、40 个稳定样本。联机按进程、阶段、动作、模式和结果分组，裁决、应用与回执另分修订号。联机首样同时计入本组统计，`n=1` 仅表示单次耗时。比较多个独立轮次时同时查看样本数、中位数、P95 与最大值。
- `preview` 为通过基本就绪检查后的施工试算，`result=-1` 表示未裁决。`authority` 包含专服内部复算。`reply` 从本机发请求到首条回执，副本安装可能另行发生。`replica` 从收齐页后开始，`validate_ms` 和 `install_ms` 分开记录。总耗时还可能包含追踪和日志成本。
- `copy_ms`、`contacts_ms`、`structure_ms`、`commit_ms` 等区间可嵌套，不能相加推算总时间。`scanned` 是遍历次数，`nodes`、`edges` 是一次操作内各次构图累计，`rounds` 仅计发生变化的轮次。`copy_bytes` 按已采样路径的构件本体计，未计动态数组。`peak_visible_bytes` 为样本结束时可见数组容量的最大值。`process_peak_rss` 来自已有客户端帧统计，含整个进程。
- 分开累计增量与快照页数和净载荷，排除修订 0 空快照。加 `--build-traffic` 另报引擎记录的 RPC 字节数，两轮需保持相同开关。保留既有组合展开、分页、解码及千件性能记录。尚未实现的缓存或体素转换没有实测值。

## 5. 整体完成后的统一采集

| 两仓本地标签 | GalaxyHaven | GameTools |
|---|---|---|
| `building-p0` | `2d594d407589b663cee531fdce3b4aa577f24a15` | `22d3f68a13419664897ab1d59d58e143b4064012` |
| `building-p1` | `df9c354b8edf99c85a06329aa00f4ac67606b4df` | `22d3f68a13419664897ab1d59d58e143b4064012` |

统一测试时按 P0、P1、P2 的顺序分别构建和采样。依赖锁 `315b353` 与此处的 GameTools 版本有差异，以下显式指定平级工作树。`+dirty` 只能标明存在本地改动，不能唯一标识源码。

在 GalaxyHaven 根目录按对应版本分别执行。下列命令留待统一验证。

~~~powershell
$env:UE_ROOT = (Resolve-Path -LiteralPath ../ThirdPart/UnrealEngine).Path
$env:GAMETOOLS_ROOT = (Resolve-Path -LiteralPath ../GameTools).Path
python -B Scripts/workspace.py build editor
python -B Tests/verify_journey.py --build-baseline Saved/BuildingBaselines/P0 --build-traffic
~~~

切换到 P1 源码，以相同配置重新构建后采集到另一新目录，再运行[离线对照](building_baseline.py)。采集 P2 时将输出目录换为 `P2`，用 `P1` 和 `P2` 做相邻阶段对照，再用 `P0` 和 `P2` 检查累计差异。

~~~powershell
python -B Scripts/workspace.py build editor
python -B Tests/verify_journey.py --build-baseline Saved/BuildingBaselines/P1 --build-traffic
python -B Tests/building_baseline.py Saved/BuildingBaselines/P0 Saved/BuildingBaselines/P1
~~~

默认包含 `BuildingServer` 和上表所有联机场景。可在脚本名后指定同一组场景以限定范围。延迟条件如 `--lag-ms 60` 单独建目录，两轮保持相同。非基线联动场景 `Mill`、`HomeReopen`、`BlueprintLibrary`、`FacilityServer` 保留在常规联机验证中。

每次运行使用新目录。整轮采集必须成功，失败时可能只留下已通过用例的文件。每份 JSON 保存两仓版本、引擎和构建配置、平台、种子 2026、网络参数、帧率设置及适用的地形和选位参数。比较时要求用例集合和除源码版本外的记录条件一致。保持同机、相同负载与启动参数，每版本多轮采样，先估算自然波动。

| 对照退出码 | 含义 |
|---|---|
| 0 | 离散行为一致。另看姿态提示与性能差值 |
| 1 | 行为不同，先定位首个分歧操作和修订 |
| 2 | 输入、场景集合或运行条件不适合直接比较 |

P1 的收益判据是保持行为一致后，固定局部操作随无关记录增长的成本下降，且批量放置和真实连锁没有显著回退。用多轮波动评估差值，暂不设未经测量的绝对耗时门槛。

## 6. P1 对照重点

P1 的 27 组结构场景直接调用正式的 [PrepareStock](../Source/GalaxyHavenGameplay/Private/Building/GHBuildingSupport.cpp)。计时从生成初始变更开始，到产出可提交的记录与分组结束。延续 P0 的场景构造、操作顺序和统计方式。原 1,024 件独立算法计时保留原模型，整屋和组合联机用例另测碰撞、扣款、同步及客户端应用。

| 对照项 | 预期及判定 |
|---|---|
| 无关构件和删除记录 | 固定八件结构时，截短只暂存被改件，补柱暂存新柱及接头变化的梁。对照 `copied`、`scanned`、`pairs` 与耗时随总记录数的变化 |
| 同一结构失锚 | 允许全部相关成员进入求解和提交。逐轮断裂摘要、组根、组员和现场槽位应一致。不能以缩小真实影响范围换取时间 |
| 组合与改建 | 对照先通过的组能否供后续组支撑或复用、失败组是否污染后续报价，以及换基准后已有断口和历史件的坐标归属 |
| 失败与发布 | 临时碰撞、残件生成或扣费失败时，旧实体、库存、修订都要保持不变。成功后核对增量顺序、附着物和双端恢复 |

读数有三个边界。第一，`contacts_ms` 包含局部候选收集，`scanned` 计入接头重建的记录访问，不计每次网格查找。第二，`peak_visible_bytes` 只统计可见数组，不含索引、变更映射和求解器内存。第三，索引缺失时可能临时建表，极大范围查询可能逐件筛选，关联基准内的历史记录仍需检查。客户端完整副本校验和开发模式的整表摘要也保留原有成本。应分开观察结构矩阵、专服裁决与客户端应用。

## 7. P2 单件几何对照重点

[单件查询](../Source/GalaxyHavenGameplay/Private/Building/GHBuildGeometry.cpp)直接读取原材规格和有序余盒。场景碰撞与地形采样仍由引擎执行。统一验证时先比较以下结果，再比较切削矩阵、接面与承载耗时。

| 对照项 | 应保持的结果 |
|---|---|
| 预览与命中 | 只有规格时可绘制且无碰撞。钻空后原材仍参与粗筛，实际命中为空。核对穿孔、擦边、绞盘、爆破与残件二次切削 |
| 接面与承载 | 核对斜撑、共边和同对多接面的次序、原材面号、断口范围与有效面积。体积与形心按原容差比较，整数载荷、返料与余数逐项一致 |
| 接地与同步 | 埋入取首个余盒中心，接地按有接触的实体盒计数。核对切断后的地锚失效、余盒顺序和双端几何摘要，复查锯木厂安装面和残件显隐 |

离线摘要无法逐项覆盖局部几何和碰撞容差。仍需结合端内断言与联机场景复核。P2 未引入体素转换或实例缓存。
