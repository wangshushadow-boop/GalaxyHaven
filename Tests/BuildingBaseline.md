# 建造框架 P0 行为与性能基线

**状态**　两仓已用本地标签固定 P0 至 P10。第 1 节保留引入基线前的历史数据。七个阶段的同机测量、原版失败、统一修正和复测结果见 [P7 验证报告](BuildingP7.md)。[2026-12-28 建造联测](BuildingVerification.md)记录了主流程、L2 复用和 60 ms 延迟回归通过，以及联动用例 `HomeReopen` 失败。P8～P10 性能基线和 P10.5 独立会话与复用会话的同机对照仍待完成。单批联机上限为 2,048 件。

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

常规基线采样要求启用开发自动化并传入 `-GHBuildBaseline`。第 9、10 节的体素和支撑对照使用独立开关。普通运行不写基线，不改请求和复制字段。

- [固定结构矩阵](../Source/GalaxyHavenGameplay/Private/Tests/GHSupportGraphTest.cpp)保留 27 组行为对照，P6 增加 9 组同基准历史采样。100、1,000、10,000 条记录分别截短、补柱和撤去唯一地锚。`unrelated` 增加远处独立件，`history` 增加其他基准的删除记录，`floor_history` 增加本基准的删除记录。这三类求解范围应为 8 件，补柱为 9 件。`connected` 接入同一承载平台，按实际连通规模扩展。万件现场直接构造为算法输入，单批联机上限不变。
- [切削矩阵](../Source/GalaxyHavenGameplay/Private/Tests/GHStockGeometryTest.cpp)共 4 组。同一根 4 m 方材开槽 1、8、16 次，另测一次贯穿切断。计时含切削和最终连通判断，核对剩余体积、连通性和重复切削不变性。余盒数单列，便于后续比较几何表示。
- 两组矩阵均单列首次，预热 3 次，分别取 20、40 个稳定样本。联机按进程、阶段、动作、模式和结果分组，裁决、应用与回执另分修订号。联机首样同时计入本组统计，`n=1` 仅表示单次耗时。比较多个独立轮次时同时查看样本数、中位数、P95 与最大值。
- `preview` 为通过基本就绪检查后的施工试算，`result=-1` 表示未裁决。`authority` 包含专服内部复算。`reply` 从本机发请求到首条回执，副本安装可能另行发生。`replica` 从收齐页后开始，`validate_ms` 和 `install_ms` 分开记录。总耗时还可能包含追踪和日志成本。
- `copy_ms`、`contacts_ms`、`structure_ms`、`commit_ms` 等区间可嵌套，不能相加推算总时间。`scanned` 是遍历次数，`nodes`、`edges` 是一次操作内各次构图累计，`rounds` 仅计发生变化的轮次。`copy_bytes` 按已采样路径的构件本体计，未计动态数组。`peak_visible_bytes` 为样本结束时可见数组容量的最大值。`process_peak_rss` 来自已有客户端帧统计，含整个进程。
- 分开累计增量与快照页数和净载荷，排除修订 0 空快照。加 `--build-traffic` 另报引擎记录的 RPC 字节数，两轮需保持相同开关。保留既有组合展开、分页、解码及千件性能记录。P7 增加现场网格、碰撞体创建、注册、启用和外观回调计时。注册耗时已包含在创建耗时内。

## 5. 整体完成后的统一采集

| 两仓本地标签 | GalaxyHaven | GameTools |
|---|---|---|
| `building-p0` | `2d594d407589b663cee531fdce3b4aa577f24a15` | `22d3f68a13419664897ab1d59d58e143b4064012` |
| `building-p1` | `df9c354b8edf99c85a06329aa00f4ac67606b4df` | `22d3f68a13419664897ab1d59d58e143b4064012` |
| `building-p2` | `1ed48875bfad73cc768dfd74790b44642a7c94ad` | `22d3f68a13419664897ab1d59d58e143b4064012` |
| `building-p3` | `9166cf24910d5acbe9d5bfbb944f85bac9c36a70` | `8e63c77b80f89a26cddd0b5c3ce701fe58178831` |
| `building-p4` | `c6dbee99eb3e9c765f6de1992c88af7a0675f1c0` | `95d0cf3aa0edb174ebb096eaf6902112986d5aa6` |
| `building-p5` | `ff051f1dadb87eba9590e1ac43c9323565ec8b28` | `88e7db6fdfde85cc377e24b5ccfbc730ec8f6746` |
| `building-p6` | `43cc01cee189dce06d8ab8fd3d36ee651d1640e8` | `9b6f026db6a20edd42042ae29abc3cc1fe94360a` |
| `building-p7` | `02ae9d98d15ecb9b1c5619e76de06065bd90665a` | `271280eb412c1130845a4af8dc8f6829df2ca511` |
| `building-p8` | `6ff9b348deb0808ef7084c7b15f04299537214dc` | `271280eb412c1130845a4af8dc8f6829df2ca511` |
| `building-p9` | `29913b9953befd8d0dabea21e977b9d451dfaafa` | `271280eb412c1130845a4af8dc8f6829df2ca511` |
| `building-p10` | `e153a48d9798f4f3a176bf257429840adf792b94` | `271280eb412c1130845a4af8dc8f6829df2ca511` |

统一测试时按 P0 至 P6 的顺序分别构建和采样。P3 使用 GameTools 的 `AssemblyIndex::reserved_bytes()` 和 `AabbIndex::size()`，P4 新增 `gametools/voxel/boxes.hpp`，P5 新增 `gametools/destruction/solver.hpp`，P6 使用 `voxel::clear_box`。每阶段用对应版本的 GameTools 和采集脚本，最后用 P6 脚本离线比较。当时的依赖锁 `315b353` 与表中的 GameTools 版本有差异，以下显式指定平级工作树。`+dirty` 只能标明存在本地改动，不能唯一标识源码。

在 GalaxyHaven 根目录按对应版本分别执行。复现 P0～P6 对照时还需要应用报告中的公共修正，并统一使用 `--quick` 和相同流量开关。`building-p7` 已含公共修正和分段采样，可直接作为 P8 的对照。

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

默认包含 `BuildingServer` 和上表所有联机场景。可在脚本名后指定同一组场景以限定范围。延迟条件如 `--lag-ms 60` 单独建目录，两轮保持相同。`HomeReopen` 和 `BridgeWorkshop` 纳入建造 L3 常规验证，与 `Mill`、`BlueprintLibrary`、`FacilityServer` 一样不参与性能基线。

每次运行使用新目录。每份 JSON 保存两仓版本、引擎和构建配置、平台、种子 2026、网络参数、帧率设置及适用的地形和选位参数。P6 在 `config.switches` 记录四个环境变量是否等于 `1`，包括 `GH_NO_BLUEPRINT_CACHE`、`GH_NO_SUPPORT_CACHE`、`GH_VOXEL_COMPARE`、`GH_SUPPORT_COMPARE`。同轮各场景开关应一致。跨轮允许更换源码版本和实验开关，开关不同或历史记录缺失时单列提示，其他条件必须一致。保持同机、相同负载与启动参数，每版本多轮采样，先估算自然波动。

| 对照退出码 | 含义 |
|---|---|
| 0 | 离散行为一致，未触发第 11 节的对照失败条件。另看姿态、分盒提示与性能差值 |
| 1 | 离散行为不同、对照存在结算差异或已开启的对照整轮未覆盖 |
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

## 8. P3 蓝图复用对照重点

个人设计按编码逐字节匹配，专服只认当前控制器登记的句柄。换材、改形或重排后重新登记。每份设计保留分组索引、相对位姿、局部半尺寸和最近一次布局的空间索引。空间索引以首件为局部原点，镜像状态相同且每件的实际范围仍被覆盖时才复用。精查继续使用本次世界包围盒与实际接面。

- 每个控制器沿用最多 8 份、8 MiB 的设计预算。单份超限时仅留当前设计。空间索引超出剩余预算时按现场计算。前序候选对总数超过成员数的 16 倍时只保留索引，按需查找。该阈值待实测，密集穿插仍可能需要平方级精查。
- 使用 `StockHouseFull` 的 14 件窗框对照首次放置与连续复制。另行覆盖镜像、换材、拖建中复用旧件、改造一组后再次放置、切换设计触发淘汰及补传。核对每组路径、接头顺序、地锚、库存、跳过原因和红框。钻损或拆改一个实例时，其余实例和保存的设计应保持原状。
- 在支持开发自动化的构建中，启动前将环境变量 `GH_NO_BLUEPRINT_CACHE` 设为 `1` 可禁用 P3 派生缓存，保留个人蓝图登记和网络传输。恢复默认后用相同参数采集到另一个目录。分别比较 P2 与 P3、P3 关闭与开启缓存、淘汰后重建和重复命中。用目录名区分开关状态。
- 蓝图预览和专服裁决的 `layout_builds`、`layout_hits` 统计空间索引构建与复用次数。`layout_pairs` 统计实际包围盒过滤后的内部前序候选，外部接头另算。`layout_bytes` 取单份布局峰值，包含设计和派生数据，不含上传字节与临时工作区。从 P6 起，构建后超预算的索引也计入构建次数和峰值，另计 `layout_discarded`。成员未压缩时沿用已取的世界包围盒，部分复用后重新计算。

## 9. P4 单件钻孔只读对照

先关闭对照，沿用第 5 节流程采集 P3、P4。另用新目录，在启动开发自动化构建前设置 `GH_VOXEL_COMPARE=1`，配合 `--build-baseline` 采集对照数据。对照会额外执行转换、校验、现场查询和日志输出，不能用这一轮的整体耗时判断默认路径是否变快。

- `BuildingServer` 中的 4 m 方材覆盖 1、8、16 次侧面开槽、整截面切断和重复空刀。单件局部原材最小角作为格原点，5 cm 一格，最多 4 × 4 × 80 格。按原刀盒裁到本件，任何边界无法精确往返时跳过。应另行覆盖截短件、清空最后一格、128 盒边界及超限拒绝。
- [单件对照](../Source/GalaxyHavenGameplay/Private/Building/GHVoxelDrill.cpp)从 P6 起复用 Voxel 整盒清除、六面连通与同材质合并。原余盒、合并整数盒和还原局部盒分别回填，逐格核对。再比较连通、体积、形心、质量、承载与返料。`ordered` 表示余量与有序余盒完全相同，决定碰撞分盒和同步摘要的输入。`first` 只比较埋入采样点。两者均为 1 相同、0 不同、-1 未比较。
- [现场对照](../Source/GalaxyHavenGameplay/Private/Building/GHVoxelScene.cpp)仅适用于有匹配现场的固定件。分盒相同直接复用结论，分盒不同时分别查询接地、比较接面，并在独立变更表中试算承载。P6 直接比较完整连锁计划、变更槽位和分组，临时试算不计入正式求解次数。`scene=-1` 表示无对应现场，0 表示一致。正值按位记录，1 接地或地锚，2 有序接面，4 断裂或脱落结果，8 试算失败。
- 联机钻孔时，专服与各客户端开启 `-GHTraceBuildSync` 后，按同一修订比较原几何摘要和各端从已发布钻损件独立重建的 `voxel` 摘要。无法转换时记录件号与跳过标记。只有实际发生钻孔并同步的修订能覆盖此项，仍需复核碰撞命中与动态残件。派生数据不进协议、库存或存档。

| `StockPerf voxel` 状态 | 含义 |
|---|---|
| `exact` | 适用对照项一致，保留相同的有序余盒 |
| `layout` | 材料占据一致，但分盒或顺序不同，不能直接替换 |
| `offgrid`、`invalid` | 边界不对格，或输入、转换结果不合法 |
| `rejected`、`limit` | 两条路径均无切削变化，或原算法、重建结果之一超过 128 盒 |
| `mismatch` | 切削、回填、派生属性或现场试算出现差异 |

按进程、状态、切前盒数及三个对照字段分组。`box_ms` 是同一刀的原余盒计算时间。`elapsed_ms` 汇总编码、编辑、重标和合并，分别见 `encode_ms`、`edit_ms`、`label_ms`、`merge_ms`。`verify_ms` 记录其余对照开销。提前返回的阶段可能未计全。工作区 `work_bytes` 只估算各阶段可见转换数组容量的峰值，未含库内部临时分配、现场副本与引擎开销。

即使单件得到 `exact`，也要在相同操作序列中复核端到端查询、重建、同步与内存成本。行为不一致、反复转换或收益不稳定时保持原路径。

## 10. P5 支撑图复用与分支对照

[承载入口](../Source/GalaxyHavenGameplay/Private/Building/GHBuildingSupport.cpp)沿用 P1 影响域，现场槽位和有效接头每次重新收集。世界级接头缓存只附带最近一张有向图及其工作区，节点、接头、端点、方向、损耗或输入次序变化时重建。锚、质量、容量和倍率按当次输入更新。无世界及非游戏线程的普通试算使用局部求解器。结构矩阵每组各自持有一份求解器，跨首样、预热和正式样本复用。

| 采集轮次 | 观察目标 |
|---|---|
| P4、P5 默认设置 | 关闭体素和分支对照。按第 5 节比较行为、首样、P95 和进程峰值，核对一服双端相同修订 |
| P5 设置 `GH_NO_SUPPORT_CACHE=1` | 关闭跨请求的支撑图与工作区复用，保留原接头几何缓存和一次连锁内的索引复用。与 P5 默认设置比较 |
| P5 设置 `GH_SUPPORT_COMPARE=1` | 独立重建同一张图，对照完整逐件结果和单接口分支结果。此轮包含额外计算，单独建目录 |

每轮从无锚且只剩一个完好物理接头的节点向内剥离。保留真实接头及方向，求解核心后逐件还原，再按原编号分载。双支点桥要分别覆盖两端承托、撤一端后另侧过载、补柱、断边和整组脱落。另行覆盖平行接头、跨组闭环、材料损伤、钻孔失锚、增加外接点和同编号换端点。编辑层级不参与分区。

- `graph_ms` 包含现场取数、接头承载和拓扑准备。`solve_ms` 包含本次锚点、重量和容量校验及求解。`compare_ms` 包含独立重建与对照。三者均在外层 `structure_ms` 内。
- `graph_builds`、`graph_hits` 统计准备成功后进入求解的重建和复用次数。`graph_bytes` 取正式求解器保留容量峰值，未含输入、返回计划、额外对照和分配器。`passes` 含收敛确认轮，原 `rounds` 只统计有变化的轮次。
- `folded` 统计对照各轮折叠的节点数。`differences` 累计同一活动图上可达状态、剩余预算、跳数、路径、逐边和逐件载荷、超载序列、切离边或脱落组不一致的轮数。独立重建与正式首轮结果、完整连锁计划或求解轮数不一致时另计一次，覆盖首个失败件、逐轮撤锚、断边和最终留存件。
- 矩阵分开记录首次耗时与稳定样本的 P95，累计计数和容量峰值包含首样与预热。对照要求实际发生折叠且无差异，须结合各输入场景核对。持续有差异或未证明端到端获益时，保留完整逐件结算。

## 11. P6 精简与职责收敛

### 计算边界

| 路径 | 本阶段改动 | 成本边界 |
|---|---|---|
| 建图与求解 | 世界、矩阵或局部调用方管理求解器，采样对象只读结果。GameTools 在准备拓扑和对齐载荷时检查编号。逐轮重算有效路径，沿用同轮下标，独立分载和分支对照继续按编号校验 | 减少重复全表检查。真实失稳仍逐轮传播，保留首个问题件和整数余量分配顺序 |
| 构件与接头 | 单次建图内保存每件的未缩放容量，按需复用连通性和世界质心。地锚与有效接头共享连通结果，面积与断口仍逐对判断 | 有 B 个余盒和 d 个接头的构件，每次建图最多做一次 O(B²) 的连通检查，原先最多 d + 1 次。节点表增加临时数值与标记，不计入 `graph_bytes` |
| 体素切削 | 游戏裁剪刀盒，GameTools 在写入前校验范围并清除材料格。无体积交集跳过清除，重复空刀返回零 | 刀盒 K 格，清除 O(K) 时间、O(1) 额外空间。转格、连通、回盒与核对单独计时。仅开发对照使用 |

### 整轮对照

采集结束和离线比较共用同一判定，按整轮统计。一个场景可以只覆盖其中一项。实际差异保留在 JSON 中并报告对应场景和分组。若用例本身提前失败，目录可能不完整。

- 体素显示 `exact + layout` 占全部刀次的比例，各状态分别计数。`layout` 表示材料占据相同、分盒不同，单独提示，不能据此替换正式路径。`mismatch` 直接判失败。只有跳过、拒绝或超限记录时，无法证明有效切削一致。
- 支撑显示实际折叠过的采样分组数与有求解轮次的分组数，另列折叠节点总数。任一 `total_differences` 非零或日志出现正差异告警即失败。告警覆盖采样区间外的调用，也可能与样本重合，两者分列。
- 已开启的对照整轮没有有效切削或没有折叠节点时，该项报告未覆盖并返回失败。开关关闭时不要求触发。旧基线缺少开关记录时标为未知。

### P6 至 P9 的两项成本

1. [蓝图逐组放置](../Source/GalaxyHavenGameplay/Private/Building/GHBlueprintDecision.cpp)按顺序试算、报价，下一组可以使用已接受的构件。[结构复核](../Source/GalaxyHavenGameplay/Private/Building/GHConstructionPlan.cpp)用 `batch_checks` 记录复核次数，`batch_existing` 和 `batch_accepted` 分别累计复制的现场件和本批先前接受件。若 G 组都涉及同一批 N 件现场结构，每组新增 k 件且前组全部纳入下轮，旧件复制次数为 `G × N + k × G × (G − 1) / 2`。例如 10 组各 14 件，仅前组成员就可能复制 630 次。这是推算值。结合 `copy_ms`、`graph_ms` 和 `solve_ms` 判断是否值得引入增量试算。保留逐组支撑、复用、缺料与整批过载拒绝的顺序。
2. [基准扩展](../Source/GalaxyHavenGameplay/Private/Building/GHBuildingGrid.cpp)的 `floor_visits` 记录访问的现场及本批成员次数，`floor_removed` 是其中已删除的次数。矩阵取首样，联机按组累计。只统计网格扩展，不含无网格的整表路径。对比 `history` 与 `floor_history`，固定八件活动结构，观察访问量和耗时是否随同基准删除数线性增长。删除件仍可能被跨基准支点和断口引用，暂保留反向查找。新增 9 组只进入性能表，跨阶段行为对照仍用原 27 组结构和 4 组切削。

## 12. P8 客户端显示复用

**已实现，待统一验证。** [现场同步](../Source/GalaxyHavenGameplay/Private/Building/GHBuildingState.cpp)完成一笔碰撞安装后，向客户端传递构件视图和变更下标。空下标表示全量同步。[显示批次](../Source/GalaxyHavenClient/Private/Building/GHBuildingBatches.cpp)跟随场景存活，切换到星图期间仍接收增量。晚进入的视图从已经就绪的现场补建。

- 近景完整和截短方材按材料与饰面复用带顶点色的标准方块，按真实长度和姿态拼入批次。每 32 个连续槽位一批，批次与蓝图组、承载关系和网络分页独立。重编组沿用原碰撞盒时不重建网格。近景钻损件单独绘制，随主盒销毁，运动残件和预览保持原路径。
- 当前按需加载下，未装碰撞体的远景固定件按剩余盒生成简模，每 256 个槽位一批。增量读取变更的 K 个槽位，重建受影响的近景 B 批和远景 D 批，最多检查 `K + 32B + 256D` 个槽位，另计余盒绘制。全量同步遍历全部记录。小改动可能增加同批重绘，槽位相邻的构件也可能在空间上相距很远，需观察剔除粒度与帧耗时。
- 从空现场连续放置未钻损方材且全部位于近景时，144 件预计用 5 个固定显示组件，265 件预计用 9 个。以上为代码推算。近景仍保留每件的碰撞体和三角形，实际绘制次数与性能需另测。
- P7 的 `notify_body_ms` 累加逐件通知，P8 统计整笔显示同步。两者均在客户端安装阶段内。对比 `StockHouseFull` 首装和门楣拆补、`StockGroup` 原地重编组、`StockEdit` 截短和 `StockFall` 脱落，同时看 `install_ms`、副本总耗时与帧尖峰。另查钻损替换、快照恢复与切出星图期间的增删。[现场验收](../Source/GalaxyHavenClient/Private/Tests/BuildingNetworkChecks.h)逐件核对碰撞、可见三角形世界坐标、绕序和面色。

## 13. P9 接头增量计算

**已实现，待统一验证。** [端点记录](../Source/GalaxyHavenGameplay/Private/Building/GHJointCache.h)借用原有世界缓存，接头按有向的上件和下件编号查找。预览、拒绝后的重试和正式提交可能使用相同编号，只有两端输入相同且该对断口未变才能复用。缓存也记录没有有效接面的结果。

| 变化 | 处理 |
|---|---|
| 实际姿态、坐标基准、材质、长度或有序钻损余盒及剩余比例改变 | 更新端点标记。遍历到相关边时重算接面、力臂和未缩放承载上限 |
| 局部断口新增、裁剪或消失 | 只标记断口涉及的构件对，两个方向分别处理。断口只换顺序不改变传力 |
| 整对断开 | 保留影响域与历史引用，直接跳过传力边 |
| 编辑分组、饰面、材料伤害值、接地或规则倍率变化 | 几何不变时沿用接头上限。用本轮有效锚点、重量和倍率重新分载 |

每轮仍遍历影响域内的节点和支撑引用。节省的是未变接头的几何精算，整栋连通时仍可能传播到所有节点。另有断边查询、余盒比较和断口差集成本，断口数量上限为每件 128。端点和有向接头分别保留最多 16,384 和 65,536 项，余盒与断口数组共用 16 MiB 容量预算，淘汰后按当前输入重算。数组预算独立于求解器的 `graph_bytes`。

### 采样与复核

- P7 的无世界结构矩阵只复用求解器。P9 [结构矩阵](../Source/GalaxyHavenGameplay/Private/Tests/GHSupportGraphTest.cpp)每组从独立空缓存开始，跨首样、预热和重复样本复用。用 `GH_NO_JOINT_CACHE=1` 采集同版关闭接头复用的基线，`GH_NO_SUPPORT_CACHE` 仍只控制求解器。对比各轮时分开报告首次和重复试算，P7 无缓存的 22 ms 无法直接代表真实世界的收益。
- `joints_ms` 在 `graph_ms` 内，记录遍历支撑引用、取值或重算及写入边表的时间。节点阶段的端点观察只计入 `graph_ms`。矩阵另记 `first_joints_ms` 和 `p95_joints_ms`。
- `joint_cold` 为首次或淘汰后重新计算，`joint_geometry` 为端点标记变化，`joint_cuts` 为仅局部断口变化，`joint_direct` 为无缓存计算。这四项之和为实际精算次数。`joint_hits` 记录复用，`joint_broken` 记录直接跳过。汇总字段加 `total_` 前缀。
- 单独开启 `GH_SUPPORT_COMPARE=1`，按原算法复算命中值，再做原有分支折叠对照。接头复核时间包含在 `joints_ms` 内，不参与常规性能比较。启用缓存时要求整轮有命中、`joint_checks` 等于命中数、`joint_differences` 和额外告警为零。另核对同编号移动、跨基准补柱、单梁截短、钻损、反向断口、撤锚、拒绝后重试及每轮断边与脱落结果。

## 14. P10 复杂组合建造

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

## 15. P10.5 分级验证与进程复用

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
