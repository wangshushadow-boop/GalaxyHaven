# GalaxyHaven 模块边界与冗余审查

本文为初稿：多数文件仅做了关键字检索，全文通读仍在进行中。

审查范围：只读核对 `.` 的模块布局、权威入口、重复规则与余留路径，并对照平级 `GameTools`（锁定提交 `573f0ea96bc6f33747400b475e41fb3c6655888f`）。未改游戏代码，未提交，未开 PR。

对照材料：`README.md`、`AGENTS.md`、`docs/module-boundaries.md`。上次设计审查见 `docs/design-review.md`。本文不重复该文的文档过时、Shipping 登录、协议版本、README 修订语义，只把模块归属、泄漏和重复规则写到源码行号。

约定基准以 `AGENTS.md` 为准。`docs/module-boundaries.md` 第 1.2 节把“Gameplay 组件可执行专服提交”写成现状，与 `AGENTS.md` 不一致；下文按约定审查。

本轮相对上一稿：补了全库覆盖表；检出 GameTools 并核对规则是否被游戏侧重写；每条重复都给出双方（或多方）文件、符号和行号；对高/中项重新打开源码试图推翻；并修正上一稿把“库存 RPC 未写 `NM_DedicatedServer`”升为高严重度的判断。

---

## 结论摘要

编译期方向清楚：Client / Server 只依赖 Gameplay；Gameplay 不 include 两端，也不依赖 Slate / UMG / SQLite。本环境检出 GameTools 后，`python3 Tests/check_layout.py` **39 项全部通过**，`tools_violations` 为 0。

结构上的主问题仍是：**全部 `UFUNCTION(Server)` 都在 Gameplay，Server 模块为 0 条**。Server 只绑定委托、SQLite 和专服 AI。建造、营地、地形 RPC、采集要求 `NM_DedicatedServer`；库存移堆、丢弃、拉弓、训练兽、本地 `Land` 只看 `HasAuthority` 或完全不看网模式。在约定的专用服务端 + 客户端拓扑下，UE 只在权威端执行 Server RPC 的 `_Implementation`，因此“缺专服字样”本身不会让专用客户端改库存。它会让 listen / standalone / 编辑器 Play 与专服走出两套结果，也让模块边界无法靠网模式代替。

建造预览与专服复算共用 `PreviewStock`，地形取点共用 `TraceBrush`，库存转移共用 GameTools `plan_transfer`。这些是共享调用，不是第二套公式。确认的重复是：同一预览函数按 `HasAuthority` 改规则；standalone 落地与专服落地并行；测试把单机路径写成验收。

GameTools 公开头未发现 UE / GalaxyHaven 类型。库存、合成、支撑求解、挖填笔刷、弹匣在游戏侧是接入而非重写。`plan_placement` / `match_sockets` / `generate_poses` / `plan_edits` 未被调用，但游戏用的是另一套方材格点与密度场模型，不能直接判为复制同一算法。

已确认：**高 1，中 9，低 6**。另有怀疑项。

---

## 覆盖表

行数为文本行。Source 881 个文件均建立了路径、行数和关键字索引（`ServerRPC` / `HasAuthority` / `NM_DedicatedServer` / `NM_Standalone` / `gametools` / `WITH_EDITOR`）。“全文阅读”指打开并读完该文件；“定点阅读”指按符号打开相关函数；“仅索引/检索”指未逐行读完。

| 范围 | 文件数 | 行数 | 全文阅读 | 定点阅读 | 仅索引或检索 | 未读 |
| --- | ---: | ---: | --- | --- | --- | --- |
| `Source/GalaxyHaven` + Target/Build | 6 | 61 | 全部 Build.cs / Target.cs、`GalaxyHavenModule.cpp` | — | — | 无 |
| `Source/GalaxyHavenGameplay` | 474 | 62345 | Build.cs、模块 cpp、本报告引用的权威/预览/库存/落地/存档文件 | 全部带 `ServerRPC` 的头、全部含 `NM_DedicatedServer` 的实现入口 | 其余生产与测试文件（含 UI 无关的生成、网格、多数自动化） | 无文件被跳过索引；多数测试正文未逐行读 |
| `Source/GalaxyHavenClient` | 284 | 50552 | 落地/场景/相机/地形取点相关文件、`GHCampEntries.cpp` 测试段 | `GalaxyMapTest.cpp` standalone 分支、建造预览调用点 | 动画、Slate 面板、多数 NetworkTest 正文 | 多数 Client 测试与表现文件未逐行读 |
| `Source/GalaxyHavenServer` | 116 | 14159 | Build.cs、`GalaxyHavenServerModule.cpp`、`GHBuildAuthority.cpp`、`GHJourneyService.cpp`、`GHOnlineSession.cpp`、`GHInventoryCommands.cpp`、`GHHarvestCommands.cpp` | 全部 Server 文件的索引行；含 Dedicated/HasAuthority 的入口 | 野怪 AI、存档 SQL、多数 Server 测试正文 | 野怪与 SQL 实现未逐行读 |
| `Source/ThirdParty/GameTools` | 1 | 30 | `GameTools.Build.cs` | — | — | 无 |
| `Plugins/` | 1 | 0 | `.gitkeep` | — | — | 无 |
| `Scripts/` | 19 文本 + 2 pyc | 2784 文本 | 各文件文首与 `workspace.py` 启动/凭据段、`galaxy_export.cpp` | `standalone_env` | 材质/动画烘焙脚本正文 | `__pycache__` 未读 |
| `Tests/` | 73 文本 + 1 pyc | 约 13112 | `check_layout.py`、`module_boundaries.py`、`wood_transfer_test.cpp`、`transit_test.cpp`、`farm_test.cpp`、`galaxy_test.cpp`、`test_economy.py`、`check_debug_isolation.py` 文首 | 各测试文首 | CSV 样例只计行；多数 `verify_*.py` / `test_*_store.py` 正文 | `__pycache__` 未读 |
| `GameTools` @ `573f0ea` | 352 | 约 35668（源与文档） | `AGENTS.md`、`README.md`、`cmake/Modules.cmake`、本报告引用的公开头 | 全部 73 个公开头经 `tools_violations`；全库检索引擎/游戏符号 | 各模块 `src/` 与单测正文 | 未逐行阅读 GameTools 实现与测试 |

未做的事：未编译 UE 目标，未跑一服双端，未构建 GameTools（`./Scripts/build.sh tools` 需要 UE SDK / 安装产物；本环境无 `UE_ROOT`、无 `BuildArtifacts/`）。因此没有运行时结论。

---

## GameTools 核对

克隆：`git clone` 到 `GameTools` 成功，并 `checkout --detach 573f0ea96bc6f33747400b475e41fb3c6655888f`。

| 检查 | 结果 |
| --- | --- |
| 公开头是否含 UE / GalaxyHaven 类型 | `tools_violations` 0 条。全库检索 `UCLASS` / `FVector` / `CoreMinimal` 无命中。文档提到 GalaxyHaven 与 Unreal，属于说明文字 |
| 公开头是否只依赖 C++20 与本模块头 | 布局检查通过 |
| 游戏是否直接 include `gametools/` | 仅 Gameplay `Private`。Client / Server 无 |
| 库存转移 | 游戏调用 `plan_transfer`：`WoodTransfer.h` 11–13、26 行；`GHInventoryComponent.cpp` 47、365 行。`wood_transfer_test.cpp` 使用同一份头。不是第二套公式 |
| 方材报价 | `GHStock.cpp` 27 行调用 `quote_batches` |
| 合成 / 工单 | `GHProductionPlans.cpp` 115、152 行调用 `plan_recipe` / `plan_order_start` |
| 支撑求解 | `GHBuildingSupport.cpp` 255、303 行调用 `StructureSolver::prepare` / `collapse`。`solver.hpp` 已包含 stability / load / collapse，故这三份公开头未在游戏里直接 include，不等于未使用 |
| 挖填 | `GHHomeTerrain.cpp` 128、143 行调用 `brush_bounds` / `apply_brush` |
| 弹匣 | `GHFirearm.cpp` 104 行调用 `Magazine::use` |
| 未直接调用的公开 API | `plan_placement`、`match_sockets`、`generate_poses`、`plan_replacement`、`plan_edits`、`cell_damage`、`vector_ops.hpp`。游戏侧吸附在 `GHStockContacts.cpp` 42–53 行 `SnapPoint`，走方材面与 `HostAnchors`，与 GameTools 的通用插槽模型不同。密度场挖填与 `plan_edits` 的材料格模型也不同。**不能据此认定游戏复制了同一函数** |
| GameTools 中的游戏专用内容 | 源码无 GalaxyHaven 类型。`modules/crafting/README.md` 第 35 行写了 GalaxyHaven 营地配方的 8 行上限，属于文档耦合 |

---

## 已经清楚的边界

- Client 目标只装 Gameplay + Client；Server 目标只装 Gameplay + Server；Game / Editor 两端都装。SQLiteCore 仅 Game / Editor / Server。
- Gameplay 私有链接 GameTools；两端互不依赖。
- 全库检索不到 Gameplay include Client / Server，也检索不到 Client include Gameplay `Private/`。
- Client 无 `Public/`；Server 无对外公开头。
- 掉落表 `LootCatalog` 不复制。野怪种群与寻路在 Server。
- 建造 / 地形 / 营地的预览或按钮调用共享函数，专服再跑一遍并核对摘要。这是复核，不是另写结算。

---

## 复核后撤回或降级的判断

| 原判断 | 复核结果 |
| --- | --- |
| 上一稿 H2：库存等 RPC 未写 `NM_DedicatedServer`，故为高严重度权威漏洞 | **降为中。** `ServerMove_Implementation`（`GHInventoryComponent.cpp` 389–403 行）确实不查网模式，`ChangeInventory`（108–122 行）也不查权威。但专用客户端上 Server RPC 的 `_Implementation` 不在本机执行；`CanSendInput`（`GHPlanetCharacter.h` 64 行）还要求 `NM_Client`。在约定拓扑下，专用客户端不能靠这条 RPC 改自己的权威库存。风险集中在 listen / standalone / 编辑器 Play，以及 Gameplay 内直接调用 `ChangeInventory` / `TryDrop` 的路径 |
| 上一稿把 `HasAuthority` 与专服门闩并列成“同一权威两套标准”的高项 | 保留为中项。建造 `CommitPlacement`（`GHBuildRequest.cpp` 78–79 行）和 `FGHBuildAuthority::Decide`（`GHBuildAuthority.cpp` 20–21 行）查专服；库存、拉弓、训练兽、`Land` 不查。两边代码都在，差异属实，但专用客户端路径被 RPC 模型挡住 |
| 设计审查：本环境 `check_layout.py` 因缺少 GameTools 失败 | **本轮已不成立。** 检出锁定提交后 39 项通过 |
| 设计审查 M6：`docs/module-boundaries.md` 仍写 GameTools `d21142c` | **仍成立。** 第 215 行仍写 `d21142c`；`dependencies.yaml` 为 `573f0ea96bc6f33747400b475e41fb3c6655888f` |
| 设计审查 M1 / M2 / M8 / L5 | 重新打开对应源码后仍成立，见下文 H1、M1、M8、M6。未发现这些条目写错文件或符号 |
| “Client 预览调用 `PreviewStock` 是重复实现” | **不成立。** Client `GHConstructionTarget.cpp` 调用的是 Gameplay 同一函数。差异在该函数内部的 `HasAuthority` 分支，见 M2 |
| “未使用的 GameTools 头说明游戏重写了规则” | **不成立。** 见上文 GameTools 表 |

---

## 已确认问题

### 高

#### H1. 全部 Server RPC 与现场提交留在 Gameplay，Server 模块没有 Server RPC

**边界如何被跨过：** Client 调用 Gameplay 公开头上的 `UFUNCTION(Server)`。裁决若存在，由 Gameplay 静态委托跳进 Server，而不是 Server 自己接收 RPC。

证据：

- Gameplay 带 `UFUNCTION(Server` 的头共 19 个，包括 `GHConstructionComponent.h`、`GHTerrainToolComponent.h`、`GHJourney.h`、`GHInventoryComponent.h`、`GHPlanetLanding.h`、`GHInventoryGameMode.h`、`GHRangedComponent.h`。
- `Source/GalaxyHavenServer` 全树检索 `UFUNCTION(Server`：**0**。
- `Source/GalaxyHavenServer/Private/GalaxyHavenServerModule.cpp` 56–59 行绑定 `Identify`、`BuildAuthority`、`Journey::Authority`。存档绑定在 38–54 行，且仅当 `IsRunningDedicatedServer()` 且存在 `-GHCharacters=`。
- `ServerBuild_Implementation`（`GHBuildRequest.cpp` 186–230 行）不检查 `NM_DedicatedServer`；专服判断在被调用的 `FGHBuildAuthority::Decide`（20–21 行）和 `CommitPlacement`（78–79 行）。委托未绑定时，230 行不会改写默认 `Invalid`，但仍推进操作号（上一稿 L2，本轮仍见该路径）。
- `ServerAct_Implementation`（`GHJourney.cpp` 121 行）要求专服且委托已绑定。
- `ServerEditTerrain_Implementation`（`GHTerrainToolComponent.cpp` 207 行）要求专服。

Gameplay 内 `HasAuthority` 约 205 处，`NM_DedicatedServer` 56 处。Client 目标会编译这些 `_Implementation`。

**为何要紧：** `AGENTS.md` 把权威提交划给 Server。现在网络入口和多数写入在共享模块，Server 是绑定层。漏检时 listen / standalone 可能写入。Client 包体带着完整权威实现。

**修改方向：** Server RPC 的 `_Implementation` 迁到 `GalaxyHavenServer`，Gameplay 只保留共享规则与复制类型；或 Gameplay RPC 只转发到 Server 接口。先统一专服门闩，再搬家。  
**规模：** 大。约 19 个头、对应 cpp、委托与测试 friend。  
**风险：** 高。RPC 所属模块变化会影响复制、自动化直接调用 `_Implementation` 的测试，以及 Client 目标链接。

---

### 中

#### M1. 权威门闩不统一（由上一稿高项降级）

**两套（多套）写法，已经分叉：**

| 入口 | 文件与行 | 门闩 |
| --- | --- | --- |
| 建造提交 | `GHBuildRequest.cpp` 78–79 `CommitPlacement` | `HasAuthority` 且 `NM_DedicatedServer` |
| 建造裁决 | `GHBuildAuthority.cpp` 20–21 `Decide` | 同上 |
| 营地 RPC | `GHJourney.cpp` 121 `ServerAct_Implementation` | `NM_DedicatedServer` |
| 地形 RPC | `GHTerrainToolComponent.cpp` 207 | `NM_DedicatedServer` |
| 采集入账 | `GHInventoryReservations.cpp` 41 `CommitHarvest` | `NM_DedicatedServer` |
| 库存移堆 | `GHInventoryComponent.cpp` 389–403 `ServerMove_Implementation` | 无网模式、无 `HasAuthority`；随后 `ChangeInventory` 108–122 行也不查 |
| 库存整理 | 同文件 413–417 `ServerSort_Implementation` | 只查 `Snapshot.Revision` |
| 丢弃 | `GHItemExchange.cpp` 123–125 `ServerDrop_Implementation` | 只查 `Snapshot.Revision` |
| 开局恢复 | `GHInventoryComponent.cpp` 246 `RestorePlayer` | 仅 `HasAuthority` |
| 拉弓 | `GHBow.cpp` 181–184 `ServerBeginBow_Implementation` | 仅 epoch 与请求号 |
| 开枪 | `GHFirearm.cpp` 84–89 `ServerFirearm_Implementation` | 仅 epoch 与请求号 |
| 训练兽换种 | `GHTrainingBeast.cpp` 119 `ChangeMonster` | 仅 `HasAuthority` |
| 训练兽开场 | 同文件 144–148 `BeginPlay` | 非权威只广播；权威创建 Brain |
| 场景落地 | `GHHomeScene.cpp` 100 `Land` | 仅 `HasAuthority` |
| 角色落地 | `GHPlanetCharacter.cpp` 222 `Land` | 仅 `HasAuthority` |

**复核后仍成立的部分：** 代码差异属实。专用客户端上这些 `_Implementation` 不在本机跑，所以不是“客户端改权威库存”的直接漏洞。  
**仍要紧的原因：** listen / standalone 上 `HasAuthority` 为真且网模式不是专服。建造 / 营地失败关闭，库存 / 拉弓 / 训练兽 / `Land` 仍可能成功。`AGENTS.md` 要求运行时检查权限，且不再维护单机。门闩集合不一致，后续按“库存也是专服权威”改规则时会漏。

**修改方向：** 凡改库存、地形、建筑、角色、生物的写入入口，统一加上与 `CommitPlacement` 相同的专服判断；listen / standalone 失败关闭。  
**规模：** 中。十余个入口，外加直接调用这些函数的测试。  
**风险：** 中。会打断仍依赖编辑器 Play 的本地路径，这与约定一致。

#### M2. 非专服仍保留本地落地、默认重生和视图自管场景

**并行的两条落地链：**

专服链：登录 → 描述核对 → 区域 CRC → `UGHPlanetLanding::LandOnSurface` → `AGHHomeScene::Land`（`GHPlanetLanding.cpp` 203–209 行调用 `Scene->Land`）。

本地链：

- `GHPlanetScene.cpp` 42 行：`bNetworkPlayer = Controller.GetNetMode() == NM_Client`
- 同文件 113–116 行：非网络玩家关闭视图时 `State->Planet().Close()`
- `GHPlanetCamera.cpp` 117 行：`Walker = bNetworkPlayer ? Cast<...>(GetPawn()) : Scene->Land(*Player.Get())`
- `GHInventoryGameMode.cpp` 40 行：非专服 `HandleStartingNewPlayer` 走 `Super`
- 同文件 50 行：`PlayerCanRestart` 仅非专服为真
- `GHGalaxySubsystem.cpp` 14–16 行：非 `NM_Client` 即生成公共星图
- `AGHHomeScene::Land` 100 行、`AGHPlanetCharacter::Land` 222 行只要求 `HasAuthority`

本地 `Land` 与专服最终调用同一函数，但本地路径不经过 `ServerSurfaceReady`。设计审查 M2 与 `docs/module-boundaries.md` 第 6 节仍指向这些入口。本轮重读后文件与行号仍对得上。

**修改方向：** 删除本地 `Land` 分支、非专服默认重生、非网络关闭场景；非专服启动直接拒绝进入可玩地表。  
**规模：** 中。Client 视图、GameMode、测试。  
**风险：** 中。编辑器直接 Play 将不能再当地表用。

#### M3. 共享预览函数按 `HasAuthority` 改规则

Client 与专服调用同一 `PreviewStock`，这不是重复实现。分叉在函数内部，且用的是 `HasAuthority` 而不是专服：

- `GHConstructionPreview.cpp` 40 行：仅非权威收集占用提示
- 同文件 94 行：件数触顶时权威端可提前返回，非权威记入 `Skipped`
- 同文件 343–344 行：超距时权威直接拒绝，非权威在已有命中时继续算红框
- 同文件 391–393 行：缺货时权威返回 `Shortage`，非权威借用最长规格
- `GHBlueprintDecision.cpp` 145 行：超距时 `PC->HasAuthority()` 则立即返回

专用客户端上 `HasAuthority` 为假，预览走宽松分支；专服复算走严格分支。这是有意的预测/提示差异。listen 本机权威端预览会走严格分支，与专用客户端预览不一致。

**修改方向：** 把“提示可继续算”留在 Client 或显式 `bPreview` 参数；提交路径只认专服，不再用 `HasAuthority` 兼任预览开关。  
**规模：** 小到中。预览函数与蓝图决策。  
**风险：** 中。改错会让预览与回执不一致。

#### M4. 库存写入停在 Gameplay，Server 只有换装与采集的薄封装

- 移堆 / 整理 / 建箱 / 存取：`GHInventoryComponent.cpp` 的 Server RPC
- 丢弃：`GHItemExchange.cpp` 123 行
- Server 侧 `GHInventoryCommands.cpp` 全文 10 行，只处理营地换装 `GH::Inventory::Equip`
- 采集：Server `GHHarvestCommands.cpp` 5–16 行 `Gather` 规划收获，真正改点位在回调；入账门闩在 Gameplay `CommitHarvest`
- 建造至少还有 Server `FGHBuildAuthority::Decide`。库存没有对等裁决类型

数量计算调用 GameTools，不是第二套加减公式。问题是模块归属和门闩。

**修改方向：** 库存 RPC 裁决迁到 Server，与 `GHPlayerTransactions` 并列；Gameplay 保留快照、预览和 GameTools 接入。  
**规模：** 中。  
**风险：** 中。存取与采集已有事务顺序，搬家时不能打乱先写档再改现场。

#### M5. 训练兽权威模拟留在 Gameplay，野怪推进在 Server

- 训练兽：`AGHTrainingBeast`、`UGHBeastBrain`、`GHBeastAI.cpp` 在 Gameplay；`BeginPlay` 144–160 行在权威端加载 StateTree
- 野怪：Actor `AGHWildBeast` 在 Gameplay；`GHWildlife.cpp` 等推进在 Server
- `GHWildBeast.h` 44–49 行把多个 Server 测试列为 `friend`

同类“权威推进、客户端看复制”落在两个模块。

**修改方向：** 训练兽 Brain 的创建与 Tick 迁到 Server，或与野怪一样只把可复制 Actor 留在 Gameplay。  
**规模：** 中。  
**风险：** 中。训练兽 StateTree 与营地召唤耦合。

#### M6. Gameplay 公开头用 friend 向 Server 测试打开内部状态

`GHWildBeast.h` 44–49 行：`FGHCombatGuardTest`、`FGHWildPopulationTest`、`FGHWildTacticTest`、`FGHSurfacePathTest`、`FGHPackCoordinatorTest`、`FGHArcheryTest`。同类 friend 还出现在 `GHHomeScene.h`、`GHPlayerSession.h`、`GHWorldCatalogs.h`。Gameplay `Public` 中 `friend class` 约 100 处。

`Public/Tests/` 向两端测试公开 `GHPlanetChecks.h` 等。`GalaxyMapTest.cpp` 的 `Chart.Home` 在 standalone 下改写地形与构件（见 M8）。

**修改方向：** 测试改为走公开查询接口；friend 收到 Private 或测试专用头。  
**规模：** 中。  
**风险：** 低到中。主要是测试改编。

#### M7. 编辑器代码进入 Runtime 的 Gameplay

- `GalaxyHavenGameplay.Build.cs` 12–13 行：编辑器目标依赖 `StateTreeEditorModule`
- `GHImportDataCommandlet.cpp`、`GHBuildTrainingTreeCommandlet.cpp`、`GHBuildWildTreeCommandlet.cpp` 住在 Runtime 模块，用 `WITH_EDITOR` 包裹
- 设计审查 L5 只写了 StateTreeEditor；本轮确认 Commandlet 也在同一模块

**修改方向：** 新建 Editor 模块承载 Commandlet 与 StateTree 编辑依赖。  
**规模：** 中。  
**风险：** 低。构建脚本要加上新模块。

#### M8. 测试把 standalone 路径写成验收，且测试文件远大于生产单文件

- `GalaxyMapTest.cpp` 1061 行：`NM_Standalone` 否则直接返回
- 同文件 1069 行：断言“单机启动后直接控制地表角色”
- 同文件 1358 行：`Chart.Home` 非 standalone 则提前返回
- 生产最大单文件约 686 行；`GalaxyMapTest.cpp` 2716 行，`JourneyNetworkTest.cpp` 1560 行，`HomeSceneTest.cpp` 1320 行
- `HomeSceneTest.cpp` 直接调用 `Land`、`ServerBuild_Implementation`、`ServerEditTerrain_Implementation`

`GHPlanetChecks::EditDigest` 是测试用全图 CRC；生产落地用 `LandingDigest`（`GHHomeStreaming.cpp` 162–176 行）。两者目的不同，测试 CRC 没有替代生产核对。问题是 standalone 用例把 M2 固定成回归条件。

**修改方向：** 删除或改为专服双端验收；`HomeSceneTest` 继续测专服规则可以，但不要依赖本地 `Land`。  
**规模：** 中。  
**风险：** 低。

#### M9. 存档编排在 Gameplay，SQLite 在 Server

- 记录、校验、`Load`、`Persist`、`CommitCharacter`、`SaveCandidate`：`GHCharacterRecord.cpp`
- `Load` 216 行：`Read` 未绑定则返回空错误，随后按新角色
- `SaveCandidate` 258 行：`Write` 未绑定则返回 true
- `CommitCharacter` 263–268 行：无控制器或保存成功则 true；失败才 `RejectLanding`
- SQLite：`GHCharacterStore.cpp` 等，由 Server 模块在专服且带 `-GHCharacters=` 时绑定

设计审查 M8 的“未绑定读档当成新角色”本轮重读 216 行后仍成立。模块含义是：共享模块定义了失败策略，Server 只提供读写函数。

**修改方向：** `Load` / 失败关闭策略收到 Server；Gameplay 只保留记录结构和复制所需字段。正式入口在声明了角色名单时，未绑定必须拒绝。  
**规模：** 中。  
**风险：** 高。改错会把坏档放成新角色，或让调试会话无法启动。

---

### 低

#### L1. 生产 UI 文件内嵌自动化点击助手

`GHCampEntries.cpp` 17 行 include `Tests/GHCampTest.h`；236–239 行实现 `ClickDefinition`。规则没有复制一份。Shipping 会裁掉 `WITH_DEV_AUTOMATION_TESTS` 段。

**修改方向：** 把点击助手移到 Client `Private/Tests`。规模小，风险低。

#### L2. 客户端 `CanBuild` 与玩法 `CanBuild` 同名

玩法判断在 `GHPlanetCatalog.h`：`CanBuild` = 家园角色。Client `SGHPlanetView::CanBuild` 再叠加本地控制。不是第二套家园规则。

**修改方向：** 客户端函数改名，避免和玩法许可混淆。规模小，风险低。

#### L3. Gameplay 公开头暴露调试 RPC 与存档委托

`GHDebug.h`、`GHCharacterRecord.h`、`GHHomeStore.h`、`GHLootTable.h` 在 Public。Client 需要调试与复制目录；存档委托不是预览所必需。

**修改方向：** 存档委托留在仅 Server 与 Gameplay 私有可见的头。规模小，风险低。

#### L4. 部分 RPC 头在 Gameplay Private

`GHPlanetLanding.h`、`GHInventoryGameMode.h`、`GHBuildingSync.h` 在 Private。Client 未直接 include。审查时要同时搜 Private。

**修改方向：** 保持 Private 即可；文档列出这些入口。规模小，风险低。

#### L5. 主模块不装配 Client / Server

`GalaxyHaven.Build.cs` 只依赖 Gameplay。两端靠 Target `ExtraModuleNames`。漏改 Target 时主模块不会报缺。

**修改方向：** 在 Target 注释或布局检查中继续锁 ExtraModuleNames（现有 `check_layout.py` 已查模块依赖）。规模小，风险低。

#### L6. GameTools 文档写入 GalaxyHaven 配方上限

`GameTools/modules/crafting/README.md` 35 行。规则库约定是游戏无关。这是文档耦合，不是代码耦合。

**修改方向：** 把具体游戏上限改成调用方约束，或移到 GalaxyHaven 文档。规模小，风险低。需改 GameTools 仓库，本次未改。

---

## 重复逻辑对照

| 领域 | 副本 | 关系 |
| --- | --- | --- |
| 建造预览 vs 专服 | Client 调 `PreviewStock`；Server `Decide` 再调同一函数并核摘要 | 共享调用，不是两套公式。内部 `HasAuthority` 分叉见 M3 |
| 地形瞄准 vs 专服 | Client `FBrushInput::Trace`（`GHBrushInput.cpp` 53–74 行）调用 `TraceBrush`；专服 `ServerEditTerrain` 重做射线 | 共享取点；专服复核偏差。有意不同 |
| 营地 | Client / Server 都可走 `SelectDefinition`；Server `Decide` 再核 | 共享 |
| 库存转移 | `WoodTransfer.h`、`GHInventoryComponent.cpp`、`wood_transfer_test.cpp` 都走 `plan_transfer` | 同一实现 |
| 落地 CRC | 生产 `LandingDigest` 162–176 行；测试 `GHPlanetChecks.h` 10–28 行 `EditDigest` | 有意不同：区域落地 vs 测试全图改动 |
| 存档 | Gameplay 记录与策略；Server SQLite | 分层，失败策略放错层，见 M9 |
| 经济试算 | `test_economy.py` 读 CSV | 路线试算，不写库存 |
| GameTools `plan_placement` 等 | 游戏未调用；`SnapPoint` 是另一模型 | 未证实为重复实现 |

建造过期：`IsCurrentSite` 在 `GHBuildAuthority.cpp` 46 行与 `GHBuildRequest.cpp` 101 行各调用一次，作用盒不同。同一函数，两次时机。不是两套过期规则。

---

## 未能完全证实的怀疑

1. listen / standalone 实机上，库存、拉弓、训练兽、本地 `Land` 各自能走到哪一步。静态路径显示门闩不一致，未启动 UE。
2. `FGHPlacedPart` 发布是否漏现场字段。快照由 `FPiece` 切片生成（`GHBuildingSnapshot.cpp` 48 行）。未跑建造联机。
3. `SnapPoint` 与 GameTools `generate_poses` 是否在数值上可对上。模型不同，未做对照实验。
4. Client 目标在未装 Server 模块时，建造委托为空；`CanSendInput` 要求 `NM_Client`。未编译 Client 目标验证符号。
5. 训练兽 StateTree 在无界面专服上是否只跑权威 Brain。未跑专服。

---

## 建议顺序

1. 统一专服门闩（M1），listen / standalone 失败关闭。这是后续搬家的前提。
2. 删除本地落地与 standalone 验收（M2、M8）。
3. 库存 RPC 补 Server 裁决，并与采集写档顺序一起核对（M4、M9）。
4. 把预览分叉改成显式预览参数（M3）。
5. 训练兽推进与野怪对齐到 Server（M5）。
6. 将 Server RPC 实现迁出 Gameplay（H1）。这一步最大，应在门闩统一之后做。
7. 收回测试 friend、拆出 Editor 模块（M6、M7）。
8. 低项随手改名、挪测试助手、改 GameTools 文档中的游戏专用句子。

以上只针对静态源码中仍成立的结构问题，不含未跑通的运行时结论。
