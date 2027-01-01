# GalaxyHaven 共享世界架构与模块边界

本文面向专用服务器和联网客户端。第 1 至 4 节按当前源码说明职责、提交顺序与依赖。第 5 节给出扩展条件，第 6 节列出验收计划。

**核心判断**　保留现有四个 UE 模块。专服决定共享世界发生了什么，玩家会话保存个人权益，角色执行当次行动。建造、库存、工单各自维护自己的状态，发起操作的一方负责协调必须同时成功的写入。新增玩法时先确定写入方、提交时机和失败后的结果，再决定是否需要新接口。

[共享世界](#world) · [数据归属](#owners) · [提交与恢复](#flows) · [配置与依赖](#content) · [模块扩展边界](#changes) · [性能与扩展条件](#dispatch) · [待办与验收](#next)

<a id="map"></a>
<a id="world"></a>

## 1. 从共享世界划分职责

甲造桥，乙挖掉桥脚，丙稍后加入。甲只付一次材料，三人最终看到一致的桥梁损毁结果。桥上的锯木厂失去支撑时，甲能领到原料还是成品，取决于失稳时的工单阶段。这个例子决定了模块之间如何协作。

### 1.1 世界、区域、实体与模拟

区域回答“在哪里”，实体回答“是谁、现在怎样”，模拟回答“什么会让它改变”。实线表示职责归属，虚线表示计算时读取的对象。图里的节点可以由现有组件共同承担。

```mermaid
flowchart LR
    H["专服进程"] --> W["星球世界 UWorld"]
    H --> L["玩家槽位"]
    L --> U["个人权益与异星工单预留"]
    W --> R["空间区域 Region"]
    W --> E["实体 Entity"]
    W --> S["世界模拟 Simulation"]
    R --> P["星球生成参数、地形与稀疏编辑"]
    R --> I["空间索引与候选查询"]
    E --> V["在线会话"]
    V -.-> U
    E --> C["角色动作与战斗"]
    E --> B["建筑、接头与脱落组"]
    E --> N["生物、地面物、箱体、营地与设施"]
    S --> F["结构受力、刚体与撞击"]
    S --> A["生态、遭遇、资源恢复"]
    S --> T["生产计时、设施复核"]
    F -.-> B
    F -.-> P
    A -.-> N
    T -.-> U
    T -.-> N
```

同一根梁的几何和断口归建筑维护。空间索引帮忙找到梁，支撑求解决定它是否脱落，工单决定失厂后如何交付。**查询范围、承重范围、模拟频率和网络接收范围分别决定。** 桥跨越了网格边界，真实接头仍然传力。玩家看不见桥的另一端，也不能忽略它的重量。

### 1.2 编译依赖和运行权限

```mermaid
flowchart TD
    M["GalaxyHaven 入口"] --> G["GalaxyHavenGameplay 共享玩法"]
    C["GalaxyHavenClient 交互与表现"] --> G
    S["GalaxyHavenServer 裁决与专服模拟"] --> G
    G --> GT["GameTools 独立 C++20 规则"]
    G --> UE["Unreal Engine"]
    M --> UE
    C --> UE
    S --> UE
```

| 工程边界 | 职责与调用方向 |
|---|---|
| [GalaxyHaven](../Source/GalaxyHaven/GalaxyHaven.Build.cs) | 引导和装配。[Game](../Source/GalaxyHaven.Target.cs) 和 [Editor](../Source/GalaxyHavenEditor.Target.cs) 装配两端。[Client](../Source/GalaxyHavenClient.Target.cs) 与 [Server](../Source/GalaxyHavenServer.Target.cs) 各自排除对端专属模块。 |
| [Gameplay](../Source/GalaxyHavenGameplay/GalaxyHavenGameplay.Build.cs) | 承载共享规则、UE 组件、网络数据、地形碰撞、移动和 GameTools 接入。组件负责收发请求、维护回执和同步现场。共享代码不能反向引用 Client 或 Server。 |
| [Server](../Source/GalaxyHavenServer/Private/GalaxyHavenServerModule.cpp) | 负责建造、地形和营地的裁决与提交，管理落地交接、角色存档、训练兽击败和调参授权。简单格位操作仍由库存组件负责。 |
| [Client](../Source/GalaxyHavenClient/GalaxyHavenClient.Build.cs) | 解释输入、组织预览和预测、显示回执及复制结果，负责相机、面板、渲染、动画与本机偏好。客户端预演不授予施工或扣费权限。 |
| [GameTools](../../GameTools/README.md) 与 UE | 前者用普通数据计算候选、数值或拒绝原因。后者管理对象、复制、移动校正、Chaos、GAS 和 StateTree。游戏定义物品编号、抽样时机、联网规则与交付条件。 |

**提交前复核现场。** [FGHBuildAuthority](../Source/GalaxyHavenServer/Private/Building/GHBuildAuthority.cpp) 在专服检查角色、场景、版本和权限，执行放置并结算。[FGHJourneyService](../Source/GalaxyHavenServer/Private/Journey/GHJourneyService.cpp) 对即时操作和延迟完工复用同一提交检查，完成后由营地组件发布回执。

<a id="owners"></a>

## 2. 谁保存数据，谁可以修改

每项事实有一个权威写入方。**定义**约束新操作，**状态**记录已发生的结果，**运行时对象**让结果在场景中生效。候选用于提交前试算，复制基线用于补发，客户端预测用于及时反馈。三者都不能独立产生第二笔结算。

### 2.1 世界、地形与建筑

| 数据 | 持有者与写入入口 | 其他模块可用什么 |
|---|---|---|
| 世界与落地 | [GameState](../Source/GalaxyHavenGameplay/Private/Galaxy/GHGalaxyGameState.cpp) 发布星图、种子、生成器版本、目录和公共参数。[落地组件](../Source/GalaxyHavenGameplay/Private/Galaxy/GHPlanetLanding.cpp) 按连接管理区域核验和超时。[连接](../Source/GalaxyHavenGameplay/Private/Galaxy/GHPlayerConnection.cpp)管理身份与重登。[专服交接与存档](../Source/GalaxyHavenServer/Private/Players/GHPlayerAuthority.cpp)在设施恢复后复核航单、权限和期限，在[角色槽位](../Source/GalaxyHavenGameplay/Private/Players/GHPlayerSlot.cpp)副本上交换各星资产。归属与航费共同落库后才替换原槽位，失败立即释放临时绑定。 | 双端生成初始地表，专服校验后提交，待地形和建筑追平再落地。超时重登恢复最后一次提交的星球和资产。 |
| 地形与场景 | [FHomeTerrain](../Source/GalaxyHavenGameplay/Public/Planet/GHHomeTerrain.h) 保存地表和稀疏编辑。[地形工具](../Source/GalaxyHavenGameplay/Private/Planet/GHTerrainToolComponent.cpp) 负责预览和回执，[专服](../Source/GalaxyHavenServer/Private/Planet/GHTerrainAuthority.cpp) 复核命中并提交变更，[HomeScene](../Source/GalaxyHavenGameplay/Private/Planet/GHHomeScene.cpp) 更新碰撞。 | [地形同步](../Source/GalaxyHavenGameplay/Private/Planet/GHTerrainSync.cpp) 补齐编辑。[建筑网格](../Source/GalaxyHavenGameplay/Private/Building/GHBuildingGrid.cpp) 和接头缓存可以重建，候选仍需精确几何判定。 |
| 构件事实 | [FPieceState](../Source/GalaxyHavenGameplay/Public/Building/GHHomeBuilding.h) 共用身份、几何、姿态、接点、钻孔、损伤与编组等字段。`HomePieces` 中的 `FPiece` 另有辅助轴、运动和碰撞体引用。 | [FGHPlacedPart](../Source/GalaxyHavenGameplay/Public/Building/GHBuildingState.h) 独立持有发布时的状态和修订号。`Buildings` 是网络基线，不能用它再次结算。 |
| 施工与组合 | [FConstructionPlan](../Source/GalaxyHavenGameplay/Public/Building/GHConstruction.h) 只对本次计算有效，记录新增、更新、保留、退役、跳过、费用与失败原因。 | [本地设计](../Source/GalaxyHavenClient/Private/Building/GHBlueprintLibrary.cpp) 与[会话登记](../Source/GalaxyHavenGameplay/Private/Building/GHBlueprintComponent.cpp) 分开。登记 ID 只证明设计可引用，施工还要复核来源、现场与材料。 |
| 固定件与残件 | [固定结构](../Source/GalaxyHavenGameplay/Private/Building/GHBuildingPhysics.cpp) 依接地、接面和载荷求解。[残件](../Source/GalaxyHavenGameplay/Private/Building/GHBuildingDebris.cpp) 的实时位姿和速度由专服刚体推进。 | 残件等成员和地形版本齐备再激活。[再断裂](../Source/GalaxyHavenGameplay/Private/Building/GHBuildingImpact.cpp) 按仍有效的边求无锚连通组，不能重新当作固定结构求承重。 |
| 增量与快照 | [PublishPieces](../Source/GalaxyHavenGameplay/Private/Building/GHBuildingSync.cpp) 推进 `BuildRevision`、发布基线与增量。每个连接单独确认。 | 客户端[校验记录和整批引用](../Source/GalaxyHavenGameplay/Private/Building/GHBuildingReplica.cpp)，缺页时补发或重取快照。恢复只更新副本和场景。 |

构件 `Id` 表示身份，数组下标只在本地有效。`FloorId` 是坐标基准，`Contacts` 记录真实接地。`HostId / LinkId / ExtraSupports` 表示接点引用，断边和局部断面决定是否传力。`AssemblyPath` 管组合选择，`GroupId` 取脱落组最小成员编号。重编组不能改变受力，复用旧件不能重复计重、计费。

### 2.2 玩家、角色与其他实体

| 归属 | 权威数据与边界 |
|---|---|
| [库存组件](../Source/GalaxyHavenGameplay/Public/Inventory/GHInventoryComponent.h) | 控制器持有 `Bag / Chest / Stock / Fractions / Layout`。数量、建材仓、回收余数与格位实例各有用途。箭数和备用弹药单独管理。箱体公开，箱内数据只随所属控制器同步。 |
| [地面物与私人箱](../Source/GalaxyHavenGameplay/Private/Inventory/GHItemExchange.cpp) | 地面物持有剩余内容。指定格丢弃保留实例语义，手持物不可直接丢下。拾取只扣实际转入量，取空才销毁。箱体提供场景身份和可达性。 |
| [玩家会话](../Source/GalaxyHavenGameplay/Public/Players/GHPlayerSession.h) | 控制器的 `UGHPlayerSession` 只向本人同步 `FGHJournal`，其中保存钱包、委托、技能、工单与掉落摘要。[实际掉落队列](../Source/GalaxyHavenGameplay/Private/Rewards/GHRewardQueue.cpp)留在专服。角色更换时，技能模块按技能簿恢复 GAS 能力。 |
| [角色](../Source/GalaxyHavenGameplay/Private/Planet/GHPlanetCharacter.cpp) | 角色挂载移动、动作、装备、[远程武器组件](../Source/GalaxyHavenGameplay/Public/Combat/GHRangedComponent.h)、骑乘、施工、绞盘和地形工具。GAS 管生命、体力、消耗和冷却。[受击与复活](../Source/GalaxyHavenGameplay/Private/Combat/GHCharacterCombat.cpp) 更新生命代次，旧命中不得作用于新生命。 |
| [装备](../Source/GalaxyHavenGameplay/Private/Planet/GHEquipment.cpp) | 换装提交来源格和布局版本，装备模块校验目标位置并计算新容量。手持状态同步实际物品编号，本地换装与远端收到新编号时从[目录](../Source/GalaxyHavenGameplay/Public/Inventory/GHItemCatalog.h)确定动作。同类武器保留各自型号，弹匣、换弹、开弓与备用弹药分别管理。 |
| [设施与公共营地](../Source/GalaxyHavenGameplay/Private/Facility/GHFieldStation.cpp) | 营地按各自恢复时间刷新资源。设施登记位置、支撑成员、使用者、运行和占用。玩家工单持有领取权及开工时锁定的配方。停机、解除占用和领取是三个不同事件。 |
| [生物](../Source/GalaxyHavenGameplay/Private/Combat/GHBeast.cpp)与[骑乘](../Source/GalaxyHavenGameplay/Private/Mount/GHMountComponent.cpp) | 训练兽使用 StateTree，[野兽](../Source/GalaxyHavenServer/Private/Planet/GHWildlife.cpp)由专服生态逻辑推进。生物按遭遇代次处理命中。独轮车跟随角色，座位代次隔离旧请求，保留下车落脚、持有物和射界检查。 |

### 2.3 生命周期与客户端

- **切换面板或失焦**　[地表视图](../Source/GalaxyHavenClient/Private/UI/Surface/GHSurfaceInput.cpp)协调模式、指针捕获和取消。[按键映射](../Source/GalaxyHavenClient/Private/Planet/GHPlanetInput.cpp)记录按下时的绑定。关面板不能撤销专服已经收到的施工。
- **返回星图**　释放地表相机、输入和临时表现。联机角色与碰撞继续存在。[根布局](../Source/GalaxyHavenClient/Private/UI/SGHRootLayout.cpp)保留快捷栏和背包界面状态，重进时[重新装配外观](../Source/GalaxyHavenClient/Private/Planet/GHPlanetActors.cpp)。
- **断线与空服**　同一专服进程内，每个玩家槽只有一个在线所有者。按凭据恢复库存、日志和待领队列。离线暂停工单，重连复核设施后续计时或按原阶段结算。游标、动作输入和回执随旧连接释放。仍有连接在分页时不能关闭场景。空服关闭前把活动残件的位姿、速度、角速度和休眠状态保存到组首件，同进程重开时恢复。
- **正式家园**　[产权规则](../Source/GalaxyHavenGameplay/Private/Home/GHHomeRules.cpp)按稳定角色名判定访问、建拆和管理权限。星位按银河种子与编号隔离。签约使用航班的开星入口，先验证地形，后扣款。重启直接按存档重建获选候选，加载范围单独同步。[专服事务](../Source/GalaxyHavenServer/Private/Players/GHHomeStore.cpp)校验产权版本，将角色与产权变更或世界快照一起写入。每星[完整快照](../Source/GalaxyHavenGameplay/Public/Home/GHHomeStore.h)上限为 64 MiB，读写与序列化共用同一上限。超限保留上次完整存档，不截断数据。星球实例统一跟踪地形、建筑和设施变更，纯角色操作不重复写世界。主星在启动、定时检查和权限判定时推进租约。自然到期先用独立 SQLite 连接将原产权版本和截止时间写入同一银河的到期记录库，再封存主库。每个星位只保留最近一次到期记录。重启时先匹配版本和截止时间，再开放访问。待封存租约继续冻结并重试，旧记录不影响重租。退租随角色事务封存。封存后只允许主人回收，原截止时间保留用于生产结算。回收等待双向航班与连接退出，保留递增版本，旧请求不能改变新租户的权益。
- **专服进程退出**　正式家园保留地表种子和版本、地形编辑、建筑与设施。箱内物资和工单按角色和星位恢复。租约、农场与市场使用[专服日历](../Source/GalaxyHavenServer/Private/Players/GHServerCalendar.cpp)保存的开机计时原点，和启动时的 UTC 对齐。异常退出又丢失开机时间依据时，旧租约冻结，未售挂单下架。普通加工暂停，农工离线最多补算 5 分钟。H1 开发场景不保存世界。

<a id="flows"></a>

## 3. 一次操作怎样提交和恢复

### 3.1 施工、扣料与地形破坏

```mermaid
flowchart TD
    UI["客户端预览、确认、发送意图"] --> Check["专服核对身份、操作号、目标与版本"]
    Check --> Plan["按现场复算施工计划与付款候选"]
    Def["定义和当前权威状态"] --> Plan
    Plan --> Stage["重连接点、求解支撑、暂存残件<br/>为仍固定的变化件准备碰撞"]
    Stage --> Gate{"准备成功且可提交付款？"}
    Gate -->|否| Reject["清理暂存，保留原现场与库存"]
    Gate -->|是| Commit["按需扣料一次，写回并发布一次"]
    Commit --> World["HomePieces、库存、复制基线"]
    Commit -.-> Receipt["操作回执"]
    Reject -.-> Receipt
    World -.-> View["客户端等待所需版本并刷新"]
    Receipt -.-> View
```

1. **规划与付款**　[选料](../Source/GalaxyHavenGameplay/Private/Building/GHStockSelection.cpp)由建造决定规格、截短、跨距和复用，库存只看数量、费用与回收余数。[FGHStockPayment](../Source/GalaxyHavenGameplay/Private/Inventory/GHStock.cpp) 只服务于本次权威复算，提交时核对源快照、库存和布局版本。无费用时跳过付款，不能把客户端候选当作专服结果。
2. **支撑与发布**　[批量校验](../Source/GalaxyHavenGameplay/Private/Building/GHBuildValidation.cpp)先登记整批 ID，再查重叠和指定接面，允许引用同批后续件。[放置预检](../Source/GalaxyHavenGameplay/Private/Building/GHBuildingSupport.cpp)发现首轮失稳或过载即可拒绝。正式结算按编辑前后接点确定受影响成员，推演连锁脱落。`ResolveSupports` 暂存残件后调用 `StageAndCharge`，失败清除临时碰撞和残件，成功才写回、发布。
3. **拆除与受损**　主动拆改查询设施的 `CheckDismantle`。调试拆除的 `CanRemoveWithoutCollapse` 先按原结构找齐成员，再排除目标试算，避免漏掉跨基准接头。冲击、钻孔和挖地仍能使占用中的设施失稳，破坏逻辑不直接退款。
4. **挖地的提交点不同**　专服重做射线、规划笔刷。采集入账失败则不改地形，免费填土不扣料。`CommitBrush` 成功后推进地形版本并刷新碰撞。地基复核失败时只重试 `PendingFootings` 里的构件，不能重复采集或回滚已发布的地形。

### 3.2 从建厂到领取

[建厂](../Source/GalaxyHavenServer/Private/Production/GHProductionService.cpp)复核建筑版本、安装面和支撑。库存和交付试算通过后才请求延迟生成，正式生成前再次复核状态。[开工](../Source/GalaxyHavenGameplay/Private/Production/GHProductionPlans.cpp)另行核对工位、工单、配方、报价和库存，扣除投入，锁定投入、产出、时长与设施编号。后续调价只影响新单。

```mermaid
flowchart LR
    Start["开工成功"] --> Run["Running 加工中"]
    Run -->|到期且支撑有效| Ready["Ready 待领成品"]
    Run -->|完工前失稳| Refund["Refund 待领原料"]
    Ready -->|完工后失稳| Camp["仍为 Ready，改到营地领取"]
    Ready --> Get{"领取条件满足且有容量？"}
    Camp --> Get
    Refund --> Get
    Get -->|否| Stay["保留原阶段和领取权"]
    Get -->|是| Done["Collected 入账一次"]
```

每个玩家在公共营地和自己的每台设施各有一个[工位](../Source/GalaxyHavenGameplay/Public/Production/GHProductionOrder.h)，可同时生产。玩家请求和工人授权都指定工位。专服同时核对工位、工单编号与阶段，避免同型机器或同号工单互相覆盖。断线或离开星球时逐工位暂停，返回后分别恢复剩余时间和台面保护。

设施按建筑版本变化复核安装面。[FGHProductionRuntime::Finish](../Source/GalaxyHavenGameplay/Private/Production/GHProductionRuntime.cpp) 在到期时也复核支撑，与设施轮询和主动销毁共用 `Lost`。正常完工只停机，领走后才解除占用。失厂后旧请求须刷新领取地点，其他工位继续运行。

<a id="services"></a>

### 3.3 营地命令、角色动作与奖励

- **授权与提交**　[角色授权](../Source/GalaxyHavenGameplay/Public/Action/GHActorIntent.h)在服务端将原角色意图与原会话绑定一次。可撤回时用 `Player()` 核对角色及会话，各业务另查权限、版本和动作。库存完成预留查询后再调用发起方的校验。提交后用 `BoundSession()` 确认保存与回执的归属。允许无玩家会话的战斗用 `Current()` 复核来源。
- **受托工作**　[请求服务](../Source/GalaxyHavenServer/Private/Journey/GHJourneyService.cpp)持有请求编号，签发工作票并接收到站或中断通知。[工人移动](../Source/GalaxyHavenServer/Private/AI/GHWorkApproach.cpp)只通知一次。[工作板](../Source/GalaxyHavenServer/Private/AI/GHWorkBoard.cpp)核对授权、认领与回执，生产服务统一提交工单。AI 与生产模块不调用玩家请求服务。跨领域共享[命令上下文](../Source/GalaxyHavenServer/Private/Action/GHJourneyCommands.h)，专服私有目录的引用关系由布局测试检查。

- **统一意图**　[UGHJourney](../Source/GalaxyHavenGameplay/Private/Journey/GHJourney.cpp) 的 `SendDefinition(Action, Id)` 处理接单、交单、指定召唤、学习、疾步、交易、建厂和配方。普通动作和方材加工保留各自参数，最终进入 `Submit`。疾步快捷键显式选择 3001。双端各自调用 [SelectDefinition](../Source/GalaxyHavenGameplay/Private/Journey/GHJourneyPlans.cpp)，专服以自己的目录复核编号、类型和版本，拒绝缺失编号与未分配命令。交单和指定召唤只按本人已接委托编号校验，沿用接单快照。
- **分开裁决**　[FGHJourneyService::Decide](../Source/GalaxyHavenServer/Private/Journey/GHJourneyService.cpp) 校验连接、受控角色和场景，按 [Route](../Source/GalaxyHavenServer/Private/Journey/GHJourneyHandlers.cpp) 分发请求。接单、交单和学习无需复制背包。[经济](../Source/GalaxyHavenGameplay/Private/Economy/GHTradePlans.cpp)试算报价与余额，[任务](../Source/GalaxyHavenGameplay/Private/Quest/GHQuestPlans.cpp)检查目标与进度，[技能](../Source/GalaxyHavenGameplay/Private/Abilities/GHAbilities.cpp)按编号授予。授予成功才提交技能簿与扣款。涉及库存的操作在发布穿戴变化前一并写入工单、奖励或钱包。
- **动作与命中**　[战斗](../Source/GalaxyHavenServer/Private/Combat/GHCombatCommands.cpp)核对生命、按压与目标，[骑乘](../Source/GalaxyHavenServer/Private/Mount/GHMountCommands.cpp)核对坐骑和座位。[动作输入](../Source/GalaxyHavenGameplay/Private/Action/GHMotionInput.cpp)按角色隔离预测与回执。匹配的松键即使出招被拒也可能结束该次按压，其他编号不能取消它。预测与专服共用[出招规则](../Source/GalaxyHavenGameplay/Private/Action/GHActionRules.cpp)。近战按[接触窗口](../Source/GalaxyHavenGameplay/Private/Combat/GHMeleeContact.cpp)命中，弓枪由专服复核。技能学习写玩家日志，实际施放由 [GAS](../Source/GalaxyHavenGameplay/Private/Abilities/GHAbilities.cpp) 提交消耗与冷却。
- **扩展战斗目标**　让可复制的 Actor 实现 [IGHCombatTarget](../Source/GalaxyHavenGameplay/Public/Combat/GHCombatTarget.h)，提供生命、遭遇代次、准入、攻击范围、目标编号与伤害处理。重生或替换时递增并复制代次。每个 [UWorld 单独登记](../Source/GalaxyHavenGameplay/Private/Combat/GHCombatTarget.cpp)弱引用，近战、锁定和弓枪共用准入检查。GameTools 的 `combat/target.hpp` 负责按优先级、距离平方、稳定编号排序。营地归属和奖励由具体玩法管理。受击表现订阅 `UGHImpactRouter::OnTargetReaction`。普通玩家未实现此接口，不会成为攻击目标。新增目标时参照[独立目标夹具](../Source/GalaxyHavenGameplay/Public/Tests/GHCombatTargetProbe.h)，回归 `Server.MeleeContact`、`Server.TrainingFight` 和 `Network.HitFeedback`。
- **奖励**　[专服结算](../Source/GalaxyHavenServer/Private/Rewards/GHQuestRewards.cpp)按遭遇代次给合格训练兽参战者分别生成掉落、推进对应委托。野兽按击败序号给击杀者发放掉落。营地与野外分别排队补发，重连保留原任务资格、种子及已抽结果。追加掉落不改变队首的领取版本。领取时满包拒绝，重试和重放都不重抽。

### 3.4 哪个版本决定请求是否有效

| 操作 | 拒绝、重放与恢复规则 |
|---|---|
| 施工 | 建造与地形在各自的[回执窗口](../Source/GalaxyHavenGameplay/Public/Interaction/GHEditHistory.h)内独立连续编号，保留最近 64 笔。相同请求重放首次结果，不重复结算。同号异内容、跳号和过期号均拒绝。地形冷却拒绝也占号，同一人重新控制角色时保留冷却。建造超时可按原号查询。 |
| 放置反馈 | 预览与回执共用提示，区分权限不足、动作冲突、遮挡、保护区和绞盘目标等拒绝原因。[FPlacementSequence](../Source/GalaxyHavenClient/Private/Building/GHPlacementSequence.h) 统一等待普通放置和蓝图放置。成功或过期均须建筑追平，回执库存版本非零时还要等库存。蓝图登记、炮击反馈与场景显示就绪各有条件。 |
| 营地会话 | 请求号递增，缓存最近 32 份请求与回执。同号同内容返回原业务结果，动作校正始终取最新权威帧。窗口外旧请求过期，不能再次触发攻击。 |
| 库存 | `Revision` 管数量、建材、箱内库存等，`Layout.Version` 管格位和实例。移动格位可以只改布局，纯建材或小数回收可以只改库存。需要两者的操作分别核对。 |
| 交易、委托和工单 | [JournalMatches](../Source/GalaxyHavenServer/Private/Action/GHPlayerTransactions.cpp) 只核对相关的钱包、委托、掉落或设施变更。商品、配方、设施分别维护目录与报价版本，接取和学习使用已核实的目录版本。领取核对工单编号、阶段及设施，沿用开工快照。无关的完工不能阻塞合法松键。 |

版本也有耗尽边界。`FGHJournal::CanAdvance` 逐工位为完工、领取和可能的失厂预留写入次数。[库存预留](../Source/GalaxyHavenGameplay/Private/Inventory/GHInventoryDelivery.cpp)同时覆盖采集委托、本地工单和异星未结工单。临近耗尽时，多单用 GameTools 的 `reserve_delivery` 按材料累计各单的成品与退料较大值，另为每单保留一次交付写入。领取只释放本单预留。

<a id="content"></a>

## 4. 配置、依赖与已经完成的调整

### 4.1 内容从哪里来，何时生效

[配置手册](../GameData/README.md)维护字段、范围和操作步骤。当前工作区有 **17 张正式 CSV、251 条数据、17 份 DataTable 资产**。这是目录和数据行统计，资产与 CSV 的逐行一致性待导入检查确认。

| 内容 | 当前定义与边界 |
|---|---|
| 物品与装备 | [Items](../GameData/Items/) 四表管理物品、近战、远程和外观，按编号合并[堆叠与容量规则](../Config/DefaultGame.ini)，共同计算物品目录版本。三端加载相同配置，专服同步版本并校验持有与使用资格。 |
| 交易、配方与设施 | [Economy](../GameData/Economy/) 三表和 [Building](../GameData/Building/) 两表定义 11 个商品、12 张配方、6 种设施及所需材料。新增同类配方改配方行和投入行，复用现有命令、计时与领取。 |
| 技能、委托和生物 | [Combat](../GameData/Combat/) 两表定义技能与效果。[World](../GameData/World/) 中四表关联委托、怪物与掉落，另有一张[星球模板表](../GameData/World/PlanetTemplates.csv)决定生成参数。专服下发公开目录，[抽样权重](../Source/GalaxyHavenGameplay/Public/Rewards/GHLootTable.h)留在专服。接单锁定目标和报酬。 |
| 业务数值 | [Business.csv](../GameData/Tuning/Business.csv) 有 76 个业务键。[调参索引](../Tests/debug_parameter_catalog.json)还包含非业务参数，运行 `python Tests/check_debug_catalog.py` 核对数量和引用。默认值装载与当前世界的运行时覆盖分开。 |

1. **导入**　[workspace.py](../Scripts/workspace.py) 先检查参数键、业务引用和索引。[导入器](../Source/GalaxyHavenGameplay/Private/Data/GHImportDataCommandlet.cpp)构造并验证候选表与跨表约束。`data --check` 用于只读比对，`data` 写入变化资产。CSV 和对应 DataTable 一起维护。
2. **发布**　专服启动时加载目录并发布有效版本。目录加载失败时保留基础场景，相关操作仍须通过目录校验。[公开目录限制](../Source/GalaxyHavenGameplay/Private/Data/GHCatalogLimits.h)为每份 128 项。[营地主面板](../Source/GalaxyHavenClient/Private/UI/Journey/GHCampPanel.cpp)组合独立的任务、技能、工位、方材和商品控件，[目录组件](../Source/GalaxyHavenClient/Private/UI/Journey/GHCampEntries.cpp)每页 16 项，界面分页不能当作网络分片。
3. **调参**　[Data](../Source/GalaxyHavenGameplay/Private/Data/GHDataTables.cpp)读取默认值，[Tuning](../Source/GalaxyHavenGameplay/Private/Debug/GHDebugTuning.cpp)持有本世界有效值。GameState 向普通客户端同步公共规则。[F10 调试会话](../Source/GalaxyHavenGameplay/Private/Debug/GHDebugComponent.cpp)另有授权、完整快照、补丁、回执和断档恢复。只有[允许保存的项目设置](../Source/GalaxyHavenGameplay/Private/Debug/GHProjectTuning.cpp)可写回，本机画面和改键归 Client。[建造参数](../Source/GalaxyHavenGameplay/Private/Building/GHBuildTuning.cpp)保留接触容差和吸附进入、退出距离，选位规则变更时在途请求需要重新预览。

<a id="rules"></a>
<a id="lock"></a>

### 4.2 GameTools 的复用范围和依赖锁

抽取的判断依据是，去掉 UE 对象、游戏编号和网络会话后，普通数据能否完整表达输入、结果和失败原因，并有实际调用者。按 GalaxyHaven 生产源码的直接头文件引用，当前游戏覆盖 GameTools [全部 17 个模块](../../GameTools/cmake/Modules.cmake)。

| 能力 | 库负责 | GalaxyHaven 保留 |
|---|---|---|
| Math、Building、Destruction | 包围盒与格网查询、轮廓裁剪、旋转、弹簧张力、方材择料、刚体放置、拖建投影、[单次命中后的耐久](../Source/GalaxyHavenGameplay/Private/Building/GHBlockMaterial.cpp)、载荷、坍塌和连通分组 | [接面与断口](../Source/GalaxyHavenGameplay/Private/Building/GHStockContacts.cpp)、[设施覆盖](../Source/GalaxyHavenGameplay/Private/Facility/GHMillSupport.cpp)、[绞盘约束](../Source/GalaxyHavenGameplay/Private/Building/GHWinch.cpp)、材料规格、强度与物理移交 |
| Action、Combat、Attributes、Skill、Equipment | 交互与战斗目标排序、动作时序、连招、命中窗口、战斗贡献资格、弹匣、拉弓与松弦、数值与资格计算 | 输入和预测、权威角色帧、命中对象、物品目录、GAS 与表现 |
| Inventory、Crafting、Resource、Economy、Quest、Loot | 多材料库存写入预算、工单交付预留、批量数量和格位运算、批量制作报价、合成与工单阶段、采集、交易、进度与操作去重、抽样 | 所有权、容量配置、工位、计时器、随机票号、真实入账与重放 |
| Planet、Terrain | 球网、短弧与空间路径、[选点与间距](../Source/GalaxyHavenGameplay/Private/Planet/GHSurfaceSites.cpp)、顶点面积与汇流、密度及挖填 | 星球模板、随机种子、[降雨与湖泊](../Source/GalaxyHavenGameplay/Private/Planet/GHHomeClimate.cpp)、河床、矿层和采集结算 |
| Voxel | 单元分块、格点采样、受影响块反查、多观察者需求合并、排序、安装和预取保留判定 | [区块加载](../Source/GalaxyHavenGameplay/Private/Planet/GHChunkStreaming.cpp)、[地形编辑](../Source/GalaxyHavenGameplay/Private/Planet/GHHomeTerrain.cpp)、碰撞和同步 |

GameTools 提交号以[依赖锁](../dependencies.yaml)的 `gametools.revision` 为准。用 `python Scripts/workspace.py build tools --locked` 核验当前依赖和安装包。UE 链接仍需对应平台的引擎工具链。

[UE 外部模块](../Source/ThirdParty/GameTools/GameTools.Build.cs)读取游戏侧 `BuildArtifacts/GameTools/<平台>` 中的安装头和静态库。开发构建允许使用平级工作树。锁定构建要求干净的指定提交，需先确认包含所需接口的 GameTools 版本已发布，再更新锁并从干净环境验证[安装消费](../Tests/gametools_install_test.cpp)。仅有本机头文件或旧安装包不足以证明可以复现。

<a id="changes"></a>

### 4.3 模块扩展边界

- 新战斗目标实现 [目标接口](../Source/GalaxyHavenGameplay/Public/Combat/GHCombatTarget.h)。UE 世界维护候选对象，目标决定阵营和资格，GameTools 比较优先级、距离和稳定编号。
- [选位](../Source/GalaxyHavenGameplay/Private/Interaction/GHSiteRay.cpp)复用 UE 射线、碰撞准备和视线检查。建造负责吸附，地形负责钻孔投影，试射工具决定距离。角色不再按工具分派选位。
- [工位](../Source/GalaxyHavenGameplay/Public/Production/GHProductionOrder.h)与[任务日志](../Source/GalaxyHavenGameplay/Public/Quest/GHQuestProgress.h)按编号操作。受击时锁定已接单范围，补发时不能给后来接的委托增加进度。营地按领域装配操作与提示。
- [换星](../Source/GalaxyHavenGameplay/Private/Galaxy/GHPlanetTravel.cpp)只接受登记的星球编号。目标监听成功且背包容量校验通过后发起旅行，抵达并验票后才转移槽位。箱子、工位、击败流水按星球隔离，随身库存和待领掉落只保留一份。离星暂停工单并保留交付预算。运行 `python Tests/verify_journey.py --quick Server PlanetTravel` 验证交接与双端往返。

<a id="size"></a>
<a id="dispatch"></a>

## 5. 性能与扩展条件

两仓使用 [building-p10](../Tests/BuildingBaseline.md) 进行同输入回归。测试数据须标明平台、版本和采样条件。

固定搭桥、拆柱、炮击和开工场景，每次只扩大一个变量。用 `GHTraceBuildSync` 区分专服与副本耗时，另测本地预览、晚加入和端到端等待。只有问题能重复出现且收益超过测量波动时，才改变相应机制。

- 增加远处无关构件与已删除历史，分别看提交复制和客户端引用校验。若要缩小检查范围，必须能识别跨批引用、断口及缺失记录。
- 增加同一承重结构的成员，单独测接点和连锁求解。增加设施时先测安装面复核，只有实际耗时随无关对象增长才考虑先用空间索引筛选。
- 增加连接数和远处并发施工，观察真实拒绝率、增量页数、补快照与首次应用时间，再决定是否调整同步范围或版本粒度。支撑规则变更见[独立设计](building-structure.md)，它会改变玩法结果。

<a id="next"></a>
<a id="verify"></a>

## 6. 待办与验收顺序

**优先处理依赖可复现性。** 先核对两仓当前修改和实际消费的接口，完成 GameTools 版本发布与依赖对齐，再从干净工作树核验锁定构建。下表是发布前验收清单。

| 顺序 | 下一步 | 完成条件 |
|---|---|---|
| 1 依赖与构建 | 全量验证 GameTools，核对安装头和静态库，按[工程说明](../README.md)检查 `--locked` 模式下的工具、Editor、Game、Client 与 Server。 | 指定提交可获取，安装消费编译与链接成功，专属目标无对端依赖。单列未构建、未打包的目标。 |
| 2 配置与协议 | 对照正式目录、调参索引与 DataTable，检查坏引用、过期报价和缺失编号。核对手持与蓝图版本。远程武器组件已挂接，弓枪的调用迁移、换装打断、自动装填和远端姿势仍需一起核对。 | 同版本三端能正确解析。非法请求在写入前拒绝，未授权调参无效，已锁定动作与旧工单不随改价漂移。 |
| 3 联机落地 | 用 `python Tests/verify_journey.py Arrival` 检查[专服落地与视角切换](../Source/GalaxyHavenClient/Private/Tests/GalaxyMapTest.cpp)，核对空服卸载和断线重登。 | 星图与轨道视角切换复用当前角色和场景。落地失败交由专服处理。 |
| 4 验证功能和成本 | 先复核调用链与失败路径，再按下表联调并复测首轮同步。 | 分开记录真实联机、注入故障、性能和打包结果。保留完整引用校验、快照恢复与调参双通道，直至有等价证据。 |

### P1 营地与玩家职责拆分记录

- 营地保留入口、请求分发与回执。各领域分别规划交易、接单、交单、学习、采集、装备、加工和领取。[共用提交检查](../Source/GalaxyHavenServer/Private/Action/GHPlayerTransactions.cpp)复核版本与交互条件，背包提交成功后才发布关联变更。[玩家会话](../Source/GalaxyHavenGameplay/Private/Players/GHPlayerSession.cpp)提供限定用途的提交方法，维护重连快照。
- 学习与恢复都通过 GAS 授予能力。相同控制者重绑保留共有技能的冷却，换主时清除旧能力与冷却。恢复失败会撤销本次授予并记录错误。GameTools 提供技能集合差异、贡献资格和最大制作批数计算。
- [商品、配方与设施](../Source/GalaxyHavenGameplay/Private/Data/GHOfferCatalog.cpp)共用行解析和复制格式，各自校验和发布。调价仅更新所属领域。委托、怪物及掉落各自计算版本，掉落表只留在专服。调参的跨域约束由[业务校验](../Source/GalaxyHavenGameplay/Private/Debug/GHBusinessValidation.cpp)负责。
- [生产](../Source/GalaxyHavenServer/Private/Production/GHProductionService.cpp)统一处理玩家和工人的工单。设施管理工位与支撑，UE 计时器随玩家会话停止和恢复。训练兽和野兽的奖励重试仅支持同一专服进程内的会话恢复。
- 本次在 Linux 上通过 GameTools 107 项、GalaxyHaven 独立 C++ 5 项、工程布局 25 项、调试隔离 7 项和 Python 回归 40 项。未准备可选动画烘焙报告，跳过 1 项。另用临时 C++ 测试程序验证目录隔离、购买回滚、延迟结算与失厂重试。引擎容器、角色授予、计时调度及表读取等使用测试替身。
- 当前环境缺少 UE 5.9 编辑器与 Linux v26 SDK，尚未完成 UE 编译和专服双端验收。下一步在配齐引擎的环境执行下列命令，核对三种位移技能与测试被动技能的恢复、失败不扣款、重放不重付、奖励隔离和失厂前后的满包重试。

```bash
python3 Scripts/workspace.py build all --locked
python3 Tests/verify_journey.py --quick SkillServer SkillVariant QuestServer QuestVariant QuestTradeSkill FightAndLoot JourneyIsolation TransactionReplay FieldHunt
python3 Tests/verify_journey.py --quick WorkOrder FacilityServer FacilityVariant ProductionPose Mill ContactServer MeleeCancel Guard Mount
python3 Tests/verify_journey.py --quick Catalog CatalogReject CatalogLateJoin
```

### P2 物品、制作、装备与库存

- **P2.1**　[物品目录](../Source/GalaxyHavenGameplay/Private/Inventory/GHItemCatalog.cpp)合并 UE 数据表和配置，定义稳定编号、堆叠、穿戴部位与能力。库存负责初始摆放和部位到格号的转换。商店、配方、设施和掉落共用目录。[报价绑定](../GameData/README.md#offer-tuning)通过 UE 配置声明用途和材料，默认值来自 Business 表。相同用途新增独立键无需改代码。
- **P2.2**　[制作](../Source/GalaxyHavenGameplay/Private/Production/GHProductionPlans.cpp)计算投入和产物。[装备规则](../Source/GalaxyHavenGameplay/Private/Inventory/GHEquipmentRules.cpp)计算新容量。[库存](../Source/GalaxyHavenGameplay/Private/Inventory/GHBagSlots.cpp)负责入格、换装与缩容。营地与背包共用角色穿戴条件，切换手持物仍可收弓。沿用 GameTools 的配方、装备、整理和缩容计算。临近版本上限时先用 `minimum_clears` 检查逐堆移出的可行性，必要时在副本上调用实际整理，再核算剩余操作和交付空间。整理只消耗格位版本。
- **P2.3**　删除按型号发放、穿脱和提示的专用入口。营地按操作与定义编号定位，显示实际用料、库存、缺口和容量。两款背包共用扩容外观。营地和直接操作分别提示空间不足、工单交付受阻、版本耗尽或状态过期。[联机用例](../Source/GalaxyHavenClient/Private/Tests/JourneyNetworkTest.cpp)在剩一个空格时卸下大背包，随后填满再换小背包，两次均验证拒绝后格位、实例、数量和版本保持原样。整理后再换回和卸下。

Linux 离线验证通过 GameTools 108 项、GalaxyHaven 独立 C++ 5 项。模拟 UE 容器与会话回调运行实际规则，覆盖双背包制作与缩容、合堆交付及调价重置。另将正式材料增至 16 种、删除可选商品 1005 和工单 2008、把正式背包改为扩容四格，并加入 65 个新报价键。[独立物品样例](../Tests/GameData/ItemVariant/)仍能单独加载。当前缺少 UE 5.9 编辑器与 Linux v26 SDK，引擎编译、数据表复核及一服双端实测尚未完成。

```bash
python3 Scripts/workspace.py build all --locked
python3 Scripts/workspace.py data --check
python3 Tests/verify_journey.py --quick ItemServer ItemVariant AllItems CraftAndWear PackActions FieldPack
python3 Tests/verify_journey.py --quick Server ArcheryInterrupt WorkOrder JourneyIsolation TransactionReplay Catalog CatalogReject CatalogLateJoin
python3 Tests/verify_journey.py --quick DebugServer DebugDomains DebugPreset DebugRace
```

### P3 星球与区域

- **P3.1**　专服按[可登陆目录](../Config/DefaultGame.ini)选择星位、模板、直径与加载策略。双端依据同一描述生成地表，核验版本与配置摘要。苔谷 A2 复用初林地貌与加载策略。铜丘 B1 调整模板中的天然铜矿阈值，纳入地表摘要。野外物种与收购范围分别由怪物目录和商品目录校验，独立于地表。专服用 GameTools 的闭区间映射选取直径，支持固定值。下局预设单独指定家园。校验拒绝伪主星与缺少水系的资源林。
- **P3.2**　[星球实例](../Source/GalaxyHavenGameplay/Public/Planet/GHPlanetInstance.h)提供世界厘米与星心局部米换算、重力和地表查询，关联地形、建筑及专服生态。地锚和区块共用坐标换算。感知和近战射线等待沿途碰撞就绪。休眠保留当代生命上限，复活才读取新配置。[星球宿主](../Source/GalaxyHavenGameplay/Private/Galaxy/GHGalaxyHost.cpp)在同一进程内按需创建独立 UE 世界。每个世界有自己的网络复制、物理和计时器。
- **P3.3**　GameTools 合并区块需求。UE 安装完成后按变化区块通知[区域组件](../Source/GalaxyHavenGameplay/Private/Planet/GHRegionPresence.cpp)。物件跨块时整批只判断一次，最后一块离场才停用。箱子和工坊自行切换碰撞与外观，区域通知无权结算工单、修改库存或删除建筑。营地和工坊按完整外观和作业区的并集订阅，施工占地不变。

下列 H1 重开用例比较实际编辑点、回填材料、构件损伤、残件与碰撞。三颗星分别核对专服和两端的种子与地形摘要。每次连接按票据槽和玩家身份核对落点，按区域、批次和修订核对碰撞。交换两端摘要的反例已通过脚本测试。

```bash
python3 Scripts/workspace.py build all --locked
python3 Tests/verify_journey.py --quick Terrain HomeReopen TrainingServer ContactServer WildServer
python3 Tests/verify_planets.py home 500 a2 --restore
```

### 飞行与星际交通

- [反重力](../Source/GalaxyHavenGameplay/Private/Planet/GHAntiGravity.cpp)核对穿戴实例、续航和胶囊经过的保护区边界，[飞船](../Source/GalaxyHavenGameplay/Private/Galaxy/GHShipComponent.cpp)管理驾驶和定时扣油，手动降落与续航失败共用限速下降和地面支撑复核。两者共用角色胶囊、球面重力、UE 飞行模式和行为限制，外翼仅用于显示。
- [星港](../Source/GalaxyHavenGameplay/Private/Galaxy/GHPort.cpp)复用库存试算、交付预留和余额规则。船、燃料和单品货舱归角色，固定虫洞归家园产权。开星后检查目标站点，再将建造与扣料共同提交，产权变动使旧票失效。
- [航线](../Source/GalaxyHavenGameplay/Private/Galaxy/GHTransit.cpp)共用 [报价规则](../Source/GalaxyHavenGameplay/Public/Galaxy/GHTransitRules.h)。星图和专服合计背包材料、随身仓、委托货物与货舱。中转报价覆盖两段，公共航班逐段校验。倒计时结束后复核登船区与总载荷。一次性票据只在专服传递，交接提交前复查两端权限和费用，最终按原换星流程将目的地与费用一起保存。
- [市场](../Source/GalaxyHavenServer/Private/Players/GHMarketStore.cpp)按专服时间写入到站标记，客户端倒计时只触发刷新。下单后货物从托管转为在途，签收或退货未入包的余量保留在原订单，只能由本人在指定站点领取。卖家收款独立结算。签收、退货及收款均使用订单条件更新和角色事务。

### 家园经营与市场

- [农场](../Source/GalaxyHavenGameplay/Private/Production/GHFarm.cpp)按星位保存批次。私人物资只存一份，农场从箱子扣料，成品入箱后才记为已结算。普通工单继续使用原工位、工人授权和交付预留。
- [玩家会话](../Source/GalaxyHavenGameplay/Private/Players/GHSessionEconomy.cpp)在登录、批次到期、存取物资和容量变化时调度生产。专服复核预览数量和库存版本，按原库存结清到期批次，按确认数量存取，再尝试复工。三步共用同一服务端时间，库存组件校验交付预留后一次提交。满仓或缺料时也记录存取时间。时钟回拨期间的变更合并为星位上的一次待复工事件，在线、离线及租期截止结算都从追平时刻处理。[生产流水](../Source/GalaxyHavenServer/Private/Players/GHFarmStore.cpp)与角色、家园变更一起提交或回滚。
- [经营入口](../Source/GalaxyHavenGameplay/Private/Economy/GHCommerce.cpp)下发工时和雇工费。市场与协作共用[服务站校验](../Source/GalaxyHavenGameplay/Private/Players/GHPlayerService.cpp)，统一检查登船状态、动作和资产版本。[交易规则](../Source/GalaxyHavenServer/Private/Economy/GHMarketTrade.cpp)校验报价并试算钱货。[市场存储](../Source/GalaxyHavenServer/Private/Players/GHMarketStore.cpp)先独立记录已到期挂单。交易与角色写入在同一事务中完成。市场、协作和星港共用[结算发布](../Source/GalaxyHavenGameplay/Private/Players/GHCharacterRecord.cpp)，只发布已提交的资产。

### 银河协作与边境争夺

- `Gameplay/Coop` 分开维护救援、公会和 F1 的规则。服务端从当前登录角色、星球和服务站构造操作上下文。击败贡献只由野外战斗提供，客户端无权指定事件、结算对象或资产增减。组织和战区都不持有家园产权。
- 同一银河各世界共用专服进度。[协作运行时](../Source/GalaxyHavenGameplay/Private/Coop/GHCoopRuntime.cpp)按主题保存计时原点。[专服时钟](../Source/GalaxyHavenServer/Private/Players/GHBootClock.cpp)提供系统启动标识和开机毫秒数，同一次开机内按原点恢复。主星定时器、玩家操作、野外命中与击败共用到期处理。一次击败的所有有效救援贡献合并提交。
- 星图提供独立的 C 至 F1 争夺航线。专服校验战区目标，只向各世界公开阶段和占领者。首道战术指令单独持久化，双方完成下令才公开本轮结果。
- [协作存档](../Source/GalaxyHavenServer/Private/Players/GHCoopStore.cpp)在到期或贡献结算前将原版本、观测时间和救援席位写入独立到期库。重启时只补算与主库版本相符的记录。计时无法恢复时，先保留已确认的超时结果，未决战局退押金，未完成的救援关闭。中断处理只在主库提交，失败时仍按原档重试，避免把新系统时间当成旧战局的超时凭据。协作进度、个人收支、库存、钱包和[公会账目](../Source/GalaxyHavenServer/Private/Players/GHGuildLedger.cpp)在主库同一事务中提交。公会账目按固定公会编号和流水序号分页，专服根据当前成员身份确定可查的公会。

### P4 交互与可选采集委托

- **P4.1**　拾取、开箱、工坊共用[交互选项](../Source/GalaxyHavenGameplay/Public/Interaction/GHInteraction.h)。GameTools 按可执行性和距离排序。UE 复核角色动作、距离和遮挡。各玩法提供候选与业务条件，专服复核余量、归属和支撑。工坊按钮、玩家和工人使用同一份[工单试算](../Source/GalaxyHavenGameplay/Private/Production/GHProductionPlans.cpp)，按当前库存判断开工、领取和退料。箱子面板每次刷新只查询一次目标，常规路径只汇总一次材料。临近版本上限时，拾取和存取的预览与专服共用[库存交付检查](../Source/GalaxyHavenGameplay/Private/Inventory/GHInventoryDelivery.cpp)。不可收取的近处包裹不会遮住其他可用目标。
- **P4.2**　[关联交易](../Source/GalaxyHavenServer/Private/Action/GHPlayerTransactions.cpp)先试算，再核对会话、日志、库存和布局版本。建箱、建厂、丢包共用[延迟生成](../Source/GalaxyHavenGameplay/Public/Inventory/GHInventoryPlacement.h)。库存和交付检查通过后才向 UE 申请实体，生成期间状态过期则取消，成功时写入库存、绑定归属或内容，再完成生成。建箱和存取通过 UE 事件分别通知背包页和箱子页。去掉了共用的回执缓存，重复提示重新计时，换页不会重放。
- **P4.3**　两端共用[接单试算](../Source/GalaxyHavenGameplay/Private/Players/GHProgressPlans.cpp)。[玩家会话](../Source/GalaxyHavenGameplay/Private/Players/GHInventoryReservations.cpp)组合采集剩余量和工单交付计划。按每次只获得一份预留日志、库存和格位写入。同材料的并行任务取最大剩余量，不同材料分别计入，每份待完成委托独立保留交单所需的日志版本。营地采集、挖掘和伐木共用[库存提交](../Source/GalaxyHavenGameplay/Private/Inventory/GHInventoryComponent.cpp)。玩家会话根据库存变化试算[委托进度](../Source/GalaxyHavenGameplay/Private/Quest/GHQuestPlans.cpp)，按新库存版本去重。无关材料不占用任务额度。正式角色的背包与进度一起写档，成功后才能扣减点位、修改地形或移除树木。同服重连保留进度和去重记录。[测试委托](../Tests/GameData/GatherQuest/Quests.csv)只在专服开发参数 `-GHGatherQuest` 下追加。

GameTools 的 `required_writes` 只计算逐份入库和整批交付前所需的写入与腾格次数。游戏分别检查成品和失厂退料，开工、存取、拾取、放置和在线或离线调参都要保留可结算的路径。临界时营地只扣可入包的目标材料，批量采集释放多余预留，地表采挖仍整批提交。

拆堆和丢包复用 GameTools 的 `move_slot`，方材扣料复用 `apply_batch`，工坊沿用 `plan_order_start` 和 `plan_collection`。UE 管理实体生命周期和通知，游戏负责权限、日志额度及配置。

Linux 离线通过 GameTools 111 项、游戏侧独立 C++ 5 项、布局与调试隔离 34 项、Python 单测 52 项。另用 UE 接口替身和 UBSan 执行实际 C++ 规则，覆盖工坊报价、延迟生成、9,500 次回执、48 万次常规存取预览、临界版本的取箱与拾取、5,200 组日志边界、150 组接单边界和 60 组采集与交付组合。启用和关闭任务的两组离线结算均剩 4 份金属、20 星币，进度分别为 5 和 0。

`GatherOff` 要求甲出售金属并确认剩余金属已入箱后再采木。乙收到这次公共资源变更后再尝试交单，验证专服拒绝未接取的委托，且他人的存箱没有改变自己的资产。

本机缺少可选动作资源、UE 5.9 和 Linux v26 SDK。`./Scripts/build.sh tools` 在工具链检查处停止。八个联机场景已核对调度计划，动作烘焙报告、引擎编译、DataTable 比对和一服双端联调仍待验证。

```bash
python3 Scripts/workspace.py build all --locked
python3 Scripts/workspace.py data --check
python3 Tests/verify_journey.py --quick Hotbar MeleeCancel FacilityVariant QuestServer GatherQuest GatherOff DebugDomains Terrain
```

### P5 通用计算与同输入对照

- **P5.1**　[方材加工](../Source/GalaxyHavenGameplay/Private/Inventory/GHStock.cpp)预览和提交共用 Crafting 的 `quote_batches`，去掉重复的批数和扣料算式。游戏负责材料规格、交付预留与实际入账。Slate 按选择、角色、目录、日志和库存版本复用报价，专服仍独立复核。
- **P5.2**　[区块需求](../Source/GalaxyHavenGameplay/Private/Planet/GHChunkStreaming.cpp)按块合并到 UE 的 `TMap`。Voxel 统一优先级、安装与预取保留规则，去掉重复键、临时集合和多余排序。游戏掌握加载半径、帧预算、场景装卸和同步范围。
- **P5.3**　训练兽和野外狩猎复用 Combat 的生命代次、距离和时限判断，删除旧贡献包装。训练兽到期失效，野外狩猎包含截止时刻。UE 和游戏仍负责角色归属、遮挡、任务和发奖。现有任务只有单一目标，工人使用 UE 分配的岗位，尚无共用的多目标进度或岗位评分规则。

以 GalaxyHaven `17c3772` 和 GameTools `e06f3ce` 为基线，使用 GCC 14.2、`-O3` 和 UE 接口替身做同输入离线对照。下表为中位耗时，不含引擎渲染、构网或网络。

| 场景 | 重构前 | 重构后 |
|---|---:|---:|
| 方材报价，每帧查询两次，每 100 帧修改输入 | 606.86 ns/帧 | 14.34 ns/帧 |
| 四名观察者，11,191 次命中合并为 4,105 块，含排序、保留和调度 | 1.637 ms/批 | 1.360 ms/批 |
| 训练兽日常筛选，4,096 条 | 6.726 μs | 9.562 μs |
| 训练兽击杀结算筛选，4,096 条 | 51.579 μs | 23.185 μs |
| 野外狩猎贡献判定，4,096 条 | 46.229 μs | 7.695 μs |

日常筛选增加了生命代次和时间有效性检查，每 4,096 条多耗时 2.836 μs。方材加工 36,000 组结果一致，其中 24,028 组拒绝后状态不变。区块 250 组场景及连续 80 次跨区、三条贡献路径各 4,096 条均通过对照。

**P5.1 边界复核**　[库存预留](../Source/GalaxyHavenGameplay/Private/Inventory/GHInventoryDelivery.cpp)在操作前计入本次写入可能占用的版本和实例编号，提交时按候选库存复核。方材、工单、存取、拾取和采集共用这项判断。剩余变更次数从 50 降至 49、无可用新编号且需交付 1 份木材时，20 份木材最多可加工 19 根，最后一个编号仍可用时可加工 20 根。

以 `1be89b6` 为基线，离线复跑 36,000 组常规加工，结果一致。另用 UE 接口替身调用实际报价和 `CommitSnapshot`，1,080 组边界结果一致，拒绝时库存不变。工单、回滚、存取及拾取对照和 UBSan 检查通过。固定同一 CPU 交替测量 6 轮，无预留、未命中缓存的单次报价中位耗时从 328.73 ns 变为 336.28 ns。

GameTools 通过 111 项单测、34 项示例和 27 项独立验证。游戏通过 5 项独立 C++ 测试、34 项布局与调试隔离检查和 52 项 Python 单测。缺可选动作资源跳过 1 项。因缺少 UE 5.9 和 Linux v26 SDK，使用工程脚本的锁写入函数对齐已发布版本并验证安装消费。七个场景仅核对调度计划，引擎编译、自动化和联机仍待验证。

### P6 日常回归

**P6.1**　运行 `python3 -B Tests/check_layout.py`。检查 UE 模块声明、构建依赖、实际 include、导出宏、动态加载与 `/Script/` 引用。Client 和 Server 只通过 Gameplay 共享玩法，只有 Gameplay 接入 GameTools。工程内依赖均为私有，公开头不得包含私有头或转引私有依赖。按 `GAMETOOLS_ROOT` 或依赖目录检查规则库的公开头，仅允许 C++20 标准头和本模块公开头，按类型命名约定拦截引擎和游戏类型。静态检查与负例能在无 UE 环境运行，宏展开与链接仍由构建验证。

**P6.2**　沿用现有测试表和正式登陆目录。新增变体时，在下表记录触及的玩法和保留改动的理由。先运行 `python3 -B Tests/test_extension_examples.py` 和 `python3 -B Tests/test_item_definitions.py`，再运行 `python3 -B Tests/verify_journey.py --suite extensions`。可用 `--level 0` 先测规则库，`--level 1` 仅跑专服检查，`--plan` 只列调度。按 `--changed-since` 筛选时，学习、制作与采集场景中的交易覆盖 Economy，星球分区覆盖 Math。

| 扩展示例 | 数据和已有玩法改动 | 必要性与验收 |
|---|---|---|
| 非位移技能 | [矿石识别 3093](../Tests/GameData/SkillVariant/Skills.csv)在[技能目录](../Source/GalaxyHavenGameplay/Private/Abilities/GHSkillCatalog.cpp)登记测试行为，在[能力模块](../Source/GalaxyHavenGameplay/Private/Abilities/GHAbilities.h)增加 `UGHPassiveAbility`，由 [SkillClass](../Source/GalaxyHavenGameplay/Private/Abilities/GHAbilities.cpp) 仅在自动化构建中映射 | 复用 GAS 授予与回收，禁止主动施放，营地和换角恢复无需区分技能。SkillServer、SkillVariant 核对购买、恢复和重放。 |
| 第二款扩容背包 | [远行背包 130](../Tests/GameData/ItemVariant/Rules.csv)和配方 2073 只改测试目录 | 沿用背部槽位和外观，容量由定义决定。ItemServer、CraftAndWear 验证两格和四格背包切换及缩容拒绝。 |
| 同类新星球 | [苔谷 A2](../Config/DefaultGame.ini)复用 A1 的 Forest 和 Wide，并单独配置荒原狼和石材收购 | 星图按模板与已发布目录显示物产，营地和专服共用商品适用范围。A2Restore 调用 `verify_planets.py a2 --restore` 同一流程，检查落点、碰撞和重连。 |
| 可选采集任务 | [委托 5291](../Tests/GameData/GatherQuest/Quests.csv)按采集前后的库存实增量推进 | 任务负责进度去重，采集和交易无需知道任务编号。QuestServer、GatherQuest、GatherOff 分别验证拒绝与重复提交、计数及关闭任务后正常交易。 |

**P6.3**　运行 `python3 -B Tests/verify_journey.py --quick UnifiedRace StockFall BridgeWorkshop`。前两场分别验证争建和脱落。第三场由[客户端](../Source/GalaxyHavenClient/Private/Tests/BridgeWorkshopNetworkTest.cpp)和[专服](../Source/GalaxyHavenServer/Private/Tests/GHBridgeWorkshopTest.cpp)在一局内完成下表流程。单独验证时只传对应场景名。

| 发起与时机 | 权威写入与验收 | 拒绝或重试 |
|---|---|---|
| 甲先搭双墩五梁桥，再铺七根台面、建锯木厂 | 建造组件复核组合并扣方材，生产服务绑定设施并扣四木。确认桥面悬空、两墩接地。铺台时居中预览覆盖七根，正式选址允许跨缝，开工时按实际足迹核对六或七根承重件。 | 预览不扣料，放置失败不发布。施工重发和争建由 UnifiedRace 核对。 |
| 乙在建厂后加入，确认公共现场再采一次木 | 采集服务提交乙的库存和营地资源。甲看到营地版本推进后开工，生产服务扣甲两木并记录原工单。 | 乙仅能看到自己的控制器，拿不到甲的私人设施引用和工单。乙的库存只增加一木，初始背包实例保持不变。过期采集不发料，失败开工不生成工单。 |
| 专服确认工单运行后击毁承重件，甲领退料并重发同号请求 | 专服记录实际承重件编号，只对其中一件调用建筑伤害接口。设施失稳通知玩家会话，生产服务按原单退两木，不发木板。 | 主动拆除受保护的台面会被拒绝。退款装不下时原单保留，重发成功请求只返回原回执。满包及完工后失厂由 Server.OrderLoss 补测。 |
| 甲换扩容背包并离开，乙留在原场景。专服确认解绑后甲以原票据重连 | 库存模块写入装备，GameMode 交接同服快照。对照两人库存、弹药、工单和外观。两件背包的实例编号非零、不同且与各自客户端一致。按建筑版本比较构件、姿态和地表校验值。 | 旧槽未释放不启动重连。甲恢复后以 1 号请求打开已有营地，再原样重发。按新控制器核对首次成功、第二次重放，日志版本、库存、格位和工单不变。 |

**历史验收记录**　当时复用 UE 自动化、复制、碰撞、计时与会话恢复，以及 GameTools 现有的建造、破坏、工单、库存和装备规则。提取旅程回执等待、铺台、晚加入与建筑校验，移除重复轮询和星球脚本对旅程入口的反向导入。未增加玩法分支或新的公用算法，依赖锁不变。

以下结果只对应 GalaxyHaven `1d8fdeb` 和 GameTools `d21142c` 的历史组合。布局检查 33 项、Python 单测 64 项、调试隔离 7 项、独立 C++ 5 项及 GameTools 全量 172 项通过。扩展套件 L0 的 56 项已计入规则库总数。可用 `python3 -B Tests/test_journey_workshop.py` 离线验证调度和日志反例。可选动作缺失，跳过烘焙报告 1 项。当时缺少 UE 5.9 及 Linux v26 工具链，未验证引擎构建和真实联机。

### 一服双端必须覆盖的场景

可从[联调入口](../Tests/verify_journey.py)选择相应场景，例如 `JourneyIsolation` 与 `TransactionReplay` 检查交错与重放，`UnifiedRace` 检查争建和缺页恢复，`StockFall` 与 `HomeReopen` 检查残件及同服重进。

| 场景 | 期望结果 |
|---|---|
| 同位争建、缺料、碰撞准备失败、同号重发 | 不重复扣料、发布或生成碰撞，拒绝原因可追踪。 |
| 普通方材、组合复用、拖放跳过与超载、改建、截短、修复、炮击 | 构件身份、费用、回收余数、轮廓与命中范围一致，历史断口保留。 |
| 跨基准挖掘、支撑重试、坍塌后钻孔、绞盘与再断裂 | 不重复采集，接头跨界传力，残件运动连续，同一进程空服重开后仍可交互。 |
| 漏增量、晚加入、回执早到、切换视图 | 地形和建筑追平后落地。施工等待所需版本，无重复外观和额外扣费。 |
| 指定格丢弃、部分拾取、私人箱、同类武器换装、纯建材变化 | 数量、实例、格位、型号及版本正确，旁观者不能读取私人库存。 |
| 建厂、开工、外力失稳、满包领取、改价后重试 | 分别覆盖完工前、同帧和完工后失稳。按原工单退料或发成品，只能领一次。 |
| 开包与失焦、连击、疾步、弓枪、换座、复活、两人参战 | 旧输入不补刀，换角色或换座后相应旧请求失效，不重复消耗与抽取，训练兽和野兽保留各自奖励语义。 |
| 公共调参、只读用户、断档重连、个人改键 | 两端公共规则最终一致，本机偏好互不影响，授权与恢复路径均有效。 |

最后在同一局串联造桥、建厂、开工、破坏、领取、换装和重进。再用一条同类配方检验扩展成本。若仅调整现有投入与产出仍需新增 RPC 或复制一套结算流程，应先回查第 3 节的职责划分。
